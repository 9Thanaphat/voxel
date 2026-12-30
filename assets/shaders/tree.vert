#version 460 core

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Extra;
layout(location = 2) in vec3 a_Normal;

// Branch:  I0=start+r0, I1=end+r1, I2=barkColor+phase
// Foliage: I0=center+radius, I1=crownCenter+rotation, I2=tint+shade, I3=phase+layer+variant+unused
layout(location = 3) in vec4 a_I0;
layout(location = 4) in vec4 a_I1;
layout(location = 5) in vec4 a_I2;
layout(location = 6) in vec4 a_I3;

uniform mat4 u_ViewProj;
uniform float u_TimeSec;
uniform int u_IsFoliage;
uniform vec3 u_WindDirAndSpeed;
uniform vec4 u_PlayerBendPos; // xyz = player torso world pos, w = bush parting radius (m)

out vec3 v_WorldPos;
out vec3 v_Normal;
out vec3 v_Color;
out vec2 v_Uv;
out float v_Shade;
out float v_Layer;

void main() {
    vec3 worldPos;
    vec3 worldNormal;

    if (u_IsFoliage == 0) {
        vec3 rawStart = a_I0.xyz;
        vec3 end = a_I1.xyz;
        vec3 axis = end - rawStart;
        float rawLen = length(axis);
        vec3 up = (rawLen > 1e-4) ? (axis / rawLen) : vec3(0.0, 1.0, 0.0);

        // Sink branch base slightly into parent joint so angled bends stay seamless
        float jointSink = a_I0.w * 0.45;
        vec3 start = rawStart - up * jointSink;
        float len = rawLen + jointSink;

        vec3 helper = (abs(up.y) > 0.92) ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0);
        vec3 right = normalize(cross(up, helper));
        vec3 forward = normalize(cross(right, up));

        float tAxis = clamp(a_Pos.y, 0.0, 1.0);
        float radial = mix(a_I0.w, a_I1.w, tAxis);
        vec3 local = right * (a_Pos.x * radial) +
                     up * (a_Pos.y * len) +
                     forward * (a_Pos.z * radial);

        float phase = a_I2.w * 6.28318530718;
        float thinness = clamp(1.0 - a_I0.w * 3.2, 0.0, 1.0);
        float tipWeight = max(a_Pos.y, 0.0) * thinness;
        vec2 windDir = (length(u_WindDirAndSpeed.xy) > 1e-4) ? normalize(u_WindDirAndSpeed.xy) : vec2(1.0, 0.0);
        vec2 windPerp = vec2(-windDir.y, windDir.x);
        float windScale = clamp(u_WindDirAndSpeed.z / 8.5, 0.08, 2.3);
        float mainWave = sin(u_TimeSec * 1.25 + phase);
        float crossWave = cos(u_TimeSec * 1.00 + phase * 1.31);
        vec2 bSway = (windDir * (0.018 + 0.036 * mainWave) + windPerp * (0.024 * crossWave)) * windScale * tipWeight;
        local.x += bSway.x;
        local.z += bSway.y;

        worldPos = start + local;
        worldNormal = normalize(right * a_Extra.x + up * a_Extra.y + forward * a_Extra.z);
        v_Color = a_I2.rgb;
        v_Uv = vec2(a_Pos.x, a_Pos.y);
        v_Shade = clamp(0.78 + 0.22 * tAxis, 0.75, 1.0);
        v_Layer = 0.0;
    } else {
        vec3 center = a_I0.xyz;
        float radius = max(a_I0.w, 1e-4);
        vec3 crown = a_I1.xyz;
        float rotation = a_I1.w;
        float variant = a_I3.z;

        vec3 aspect = (a_I3.y > 0.5) ? vec3(2.05, 1.65, 2.05) : vec3(1.92, 1.72, 1.92);
        vec3 local = a_Pos * (radius * aspect);

        float tilt = (mod(variant, 3.0) - 1.0) * 0.14;
        float ct = cos(tilt);
        float st = sin(tilt);
        local = vec3(local.x, ct * local.y - st * local.z, st * local.y + ct * local.z);

        float c = cos(rotation);
        float s = sin(rotation);
        local = vec3(c * local.x + s * local.z, local.y, -s * local.x + c * local.z);

        float phase = a_I3.x * 6.28318530718;
        float heightWeight = clamp((center.y - crown.y) * 0.16 + 1.0, 0.55, 1.45);
        vec2 windDir = (length(u_WindDirAndSpeed.xy) > 1e-4) ? normalize(u_WindDirAndSpeed.xy) : vec2(1.0, 0.0);
        vec2 windPerp = vec2(-windDir.y, windDir.x);
        float windScale = clamp(u_WindDirAndSpeed.z / 8.5, 0.08, 2.3);
        float flutter = sin(u_TimeSec * 2.55 + phase * 1.9 + a_Pos.x * 2.2) * (0.016 * windScale);
        float mainWave = sin(u_TimeSec * 1.35 + phase);
        float crossWave = cos(u_TimeSec * 1.08 + phase * 1.17);
        vec2 fSway = (windDir * (0.032 + 0.058 * mainWave) + windPerp * (0.040 * crossWave)) * windScale * heightWeight;
        vec3 sway = vec3(fSway.x + flutter, flutter * 0.4, fSway.y);

        worldPos = center + local + sway;

        // Interactive bush / low canopy parting when player brushes through tree foliage!
        float bendRad = u_PlayerBendPos.w;
        if (bendRad > 0.01) {
            vec3 away = worldPos - u_PlayerBendPos.xyz;
            float dist = length(away);
            float push = 1.0 - smoothstep(0.22, bendRad, dist);
            if (push > 0.001) {
                vec3 pushDir = normalize(vec3(away.x, away.y * 0.35, away.z) + vec3(1e-4));
                worldPos += pushDir * (push * push * 0.58);
            }
        }

        // Spherical whole-crown + local puff normal hides X-card seams for lush volumetric foliage
        vec3 crownDir = (worldPos - crown) + vec3(0.0, 0.55, 0.0);
        vec3 puffDir = local + vec3(0.0, radius * 0.45, 0.0);
        worldNormal = normalize(normalize(crownDir + 1e-4) * 0.62 + normalize(puffDir + 1e-4) * 0.38);

        vec2 uv = a_Extra.xy;
        if (mod(variant, 2.0) >= 0.9) {
            uv.x = 1.0 - uv.x;
        }
        v_Color = a_I2.rgb;
        v_Uv = uv;
        v_Shade = a_I2.a;
        v_Layer = a_I3.y;
    }

    v_WorldPos = worldPos;
    v_Normal = normalize(worldNormal);
    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
}
