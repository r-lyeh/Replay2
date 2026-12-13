#version 450
#extension GL_GOOGLE_include_directive : require
// shadow.vert for animated meshes: posed first (skin.glsl)
layout(location = 0) in vec3 a_pos;
layout(location = 3) in vec4 i_m0;
layout(location = 4) in vec4 i_m1;
layout(location = 5) in vec4 i_m2;
layout(location = 6) in vec4 i_m3;
layout(location = 11) in vec4 i_flags;
layout(set = 1, binding = 0) uniform Pass { mat4 light_vp; } u;
#include "skin.glsl"
void main() {
    vec3 pos = a_pos, normal = vec3(0.0);
    posed(i_flags, pos, normal);
    gl_Position = u.light_vp * (mat4(i_m0, i_m1, i_m2, i_m3) * vec4(pos, 1.0));
}
