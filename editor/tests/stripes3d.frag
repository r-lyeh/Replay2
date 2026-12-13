#version 450
#extension GL_GOOGLE_include_directive : require
#include "material3d.glsl"
// replay2 --test's 3D material: stripes across the uv (param 0 of them a side), lit as the built-in shader is
vec4 material(vec2 uv, vec4 color, vec3 normal) {
    float s = step(0.5, fract(uv.x * param(0)));
    return lit(vec4(mix(color.rgb, vec3(1.0), s * 0.8), color.a), normal);
}
