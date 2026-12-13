#version 450
// the shadow map: a mesh's depth as the sun sees it (instanced as mesh.vert: the model matrix an instance)
layout(location = 0) in vec3 a_pos;
layout(location = 3) in vec4 i_m0;
layout(location = 4) in vec4 i_m1;
layout(location = 5) in vec4 i_m2;
layout(location = 6) in vec4 i_m3;
layout(set = 1, binding = 0) uniform Pass { mat4 light_vp; } u;
void main() { gl_Position = u.light_vp * (mat4(i_m0, i_m1, i_m2, i_m3) * vec4(a_pos, 1.0)); }
