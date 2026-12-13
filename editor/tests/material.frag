#version 450
#extension GL_GOOGLE_include_directive : require
#include "material.glsl"
// replay2 --test's material: the image inverted, times params 0..2; blue is the clock's fraction, green times
// the image's width / 8 (an 8 x 8 picture: 1). Compiled: python tools/shaders.py tests
vec4 material(vec2 uv, vec4 color) {
    vec4 t = tex(uv);
    vec3 c = (vec3(1.0) - t.rgb) * vec3(param(0), param(1), param(2));
    return vec4(c.r, c.g * u_size.x / 8.0, fract(u_time), 1.0);
}
