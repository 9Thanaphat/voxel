#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"
// Pure depth-only shadow fragment shader (ZERO discard -> maximum hardware Hi-Z shadow rasterization speed!)
void main() {}
