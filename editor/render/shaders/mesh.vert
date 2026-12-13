#version 450
// rd_sdl: 3D meshes (rd_pass3), instanced: the mesh's positions, normals, uv a vertex; each copy's model matrix,
// normal matrix, colour and flags an instance (the items of a pass that share a mesh and an image: one draw)
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec4 i_m0;                    // the model matrix's columns
layout(location = 4) in vec4 i_m1;
layout(location = 5) in vec4 i_m2;
layout(location = 6) in vec4 i_m3;
layout(location = 7) in vec4 i_n0;                    // the normal matrix's (3x3: xyz)
layout(location = 8) in vec4 i_n1;
layout(location = 9) in vec4 i_n2;
layout(location = 10) in vec4 i_color;                // straight alpha
layout(location = 11) in vec4 i_flags;                // x: unlit (1: the colour as it is); y: foliage (its uv: sway, fade)
layout(location = 12) in vec4 a_color;                // the vertex's colour (a glTF's; white for the others)
layout(location = 0) out vec3 v_normal;
layout(location = 1) out vec2 v_uv;
layout(location = 2) out vec4 v_light;                // the point in the sun's clip space (shadows)
layout(location = 3) out vec4 v_color;
layout(location = 4) flat out float v_unlit;
layout(location = 5) out float v_fade;                // (foliage: 1 whole, 0 gone: far off)
layout(set = 1, binding = 0) uniform Pass { mat4 vp; mat4 light_vp; vec4 eye_time; } u;   // (the eye xyz, the time w: seconds)
void main() {
    vec4 world = mat4(i_m0, i_m1, i_m2, i_m3) * vec4(a_pos, 1.0);
    v_normal = mat3(i_n0.xyz, i_n1.xyz, i_n2.xyz) * a_normal;
    v_uv = a_uv;
    v_fade = 1.0;
    if (i_flags.y > 0.5) {                            // foliage (meshes.c): uv.x how far it sways (m), uv.y whole up to (m)
        float t = u.eye_time.w, ph = world.x * 0.37 + world.z * 0.29;
        world.x += sin(t * 1.9 + ph) * a_uv.x;
        world.z += cos(t * 1.4 + ph * 1.3) * a_uv.x * 0.6;
        if (a_uv.y > 0.0) v_fade = clamp((a_uv.y * 1.2 - distance(world.xyz, u.eye_time.xyz)) / (a_uv.y * 0.2), 0.0, 1.0);
        v_uv = vec2(0.0);
    }
    v_light = u.light_vp * world;
    v_color = i_color * a_color;
    v_unlit = i_flags.x;
    gl_Position = u.vp * world;
}
