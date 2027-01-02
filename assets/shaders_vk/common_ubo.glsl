// Shared Vulkan 1.3 FrameGlobalUBO (Set 0, Binding 0) + PushConstants + Shadow Helper.
// Exact std140 mirror of voxel::vk::FrameGlobalUBO & voxel::vk::DrawPushConstants (VkShaderData.hpp).

layout(set = 0, binding = 0, std140) uniform FrameGlobalUBO {
    mat4 viewProj;
    mat4 lightViewProj;
    mat4 invRotViewProj;

    vec4 cameraPosTime;        // xyz = u_CameraPos, w = u_TimeSec
    vec4 sunDirNightVis;       // xyz = u_SunDir, w = u_NightVis
    vec4 sunColorFogStart;     // xyz = u_SunColor, w = u_FogStart
    vec4 ambientGroundFogEnd;  // xyz = u_AmbientGround, w = u_FogEnd
    vec4 ambientSkyGrassStart; // xyz = u_AmbientSky, w = u_GrassFadeStart
    vec4 sunDiskColorStrength; // xyz = u_SunDiskColor, w = u_SunDiskStrength
    vec4 skyExtra;             // x = sunDiskSharpness, y = grassFadeEnd, zw = cloudDriftXZ
    vec4 viewportLilyFade;     // xy = u_Viewport, z = lilyFadeStart, w = lilyFadeEnd

    vec4 skyStops[4];          // xyz = u_SkyStops[0..3]
    vec4 skyStopPos;
    vec4 valleyFogParams;
    vec4 underwaterParams;
    vec4 windDirSpeed;         // xyz = u_WindDirAndSpeed
    vec4 playerBendPos;
    vec4 seasonParams;
    vec4 seasonWeights;
    vec4 playerWaterRing;
    vec4 weatherParams;

    ivec4 intParams;           // xy = u_LoadedOrigin, z = u_PointLightCount, w = u_WaterRippleCount

    vec4 pointLightPosRadius[8];
    vec4 pointLightColor[8];
    vec4 waterRipples[12];
} g_Frame;

layout(set = 0, binding = 1, std430) readonly buffer ChunkOriginSSBO {
    vec4 origins[];
} g_ChunkOrigins;

layout(push_constant) uniform DrawPushConstants {
    mat4 model;
    vec4 param0;
    vec4 param1;
    vec4 param2;
} g_Push;

// Global UBO aliases (1:1 with OpenGL shader names so lighting/wind/water math stays identical)
#define u_ViewProj            g_Frame.viewProj
#define u_LightViewProj       g_Frame.lightViewProj
#define u_InvRotViewProj      g_Frame.invRotViewProj
#define u_CameraPos           g_Frame.cameraPosTime.xyz
#define u_TimeSec             g_Frame.cameraPosTime.w
#define u_SunDir              g_Frame.sunDirNightVis.xyz
#define u_NightVis            g_Frame.sunDirNightVis.w
#define u_SunColor            g_Frame.sunColorFogStart.xyz
#define u_FogStart            g_Frame.sunColorFogStart.w
#define u_AmbientGround       g_Frame.ambientGroundFogEnd.xyz
#define u_FogEnd              g_Frame.ambientGroundFogEnd.w
#define u_AmbientSky          g_Frame.ambientSkyGrassStart.xyz
#define u_GrassFadeStart      g_Frame.ambientSkyGrassStart.w
#define u_SunDiskColor        g_Frame.sunDiskColorStrength.xyz
#define u_SunDiskStrength     g_Frame.sunDiskColorStrength.w
#define u_SunDiskSharpness    g_Frame.skyExtra.x
#define u_GrassFadeEnd        g_Frame.skyExtra.y
#define u_CloudDriftXZ        g_Frame.skyExtra.zw
#define u_Viewport            g_Frame.viewportLilyFade.xy
#define u_FadeStart           g_Frame.viewportLilyFade.z
#define u_FadeEnd             g_Frame.viewportLilyFade.w
#define u_SkyStopPos          g_Frame.skyStopPos
#define u_ValleyFogParams     g_Frame.valleyFogParams
#define u_UnderwaterParams    g_Frame.underwaterParams
#define u_WindDirAndSpeed     g_Frame.windDirSpeed.xyz
#define u_PlayerBendPos       g_Frame.playerBendPos
#define u_SeasonParams        g_Frame.seasonParams
#define u_SeasonWeights       g_Frame.seasonWeights
#define u_PlayerWaterRing     g_Frame.playerWaterRing
#define u_WeatherParams       g_Frame.weatherParams
#define u_LoadedOrigin        g_Frame.intParams.xy
#define u_PointLightCount     g_Frame.intParams.z
#define u_WaterRippleCount    g_Frame.intParams.w
#define u_PointLightPosRadius g_Frame.pointLightPosRadius
#define u_PointLightColor     g_Frame.pointLightColor
#define u_WaterRipples        g_Frame.waterRipples

// Per-draw Push Constant aliases
#define u_Model               g_Push.model
#define u_Lit                 g_Push.param0.x
#define u_CharAmount          g_Push.param0.y
#define u_GhostAlpha          g_Push.param0.z
#define u_IsFoliage           int(g_Push.param0.x + 0.5)
#define u_BoxMin              g_Push.param0.xyz
#define u_TintColor           g_Push.param1.xyz
#define u_BoxMax              g_Push.param1.xyz
#define u_Color               g_Push.param2

// Maps Vulkan clip-space light coordinates (orthoRH_ZO + negative viewport height)
// to shadow map UV [0..1]^2 and depth [0..1].
vec3 vkShadowProject(vec4 lightSpacePos) {
    vec3 proj = lightSpacePos.xyz / lightSpacePos.w;
    return vec3(proj.x * 0.5 + 0.5, 0.5 - proj.y * 0.5, proj.z);
}

// Helper for sky gradient stop lookup (vec4 -> vec3)
vec3 vkSkyStop(int idx) {
    return g_Frame.skyStops[idx].xyz;
}
