#version 450
// rd_sdl: 2D triangles, coloured and textured (an rd_item: draw2d's shapes, images and text), 2x3 transform
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in vec4 a_color;                 // u8 x4, normalized; straight alpha
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_color;
layout(set = 1, binding = 0) uniform Xform { vec4 row0; vec4 row1; } u;   // x' = row0.xyz . (x,y,1)
void main() {
    vec3 p = vec3(a_pos, 1.0);
    v_uv = a_uv;
    v_color = a_color;
    gl_Position = vec4(dot(u.row0.xyz, p), dot(u.row1.xyz, p), 0.0, 1.0);
}
