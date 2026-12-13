// material3d.glsl: what a 3D material's fragment shader (a world's assets/<name>.frag, on a mesh node) is written
// against. Yours:
//
//   #version 450
//   #extension GL_GOOGLE_include_directive : require
//   #include "material3d.glsl"
//   vec4 material(vec2 uv, vec4 color, vec3 normal) {   // its uv, its colour (the node's times the vertex's),
//       return lit(tex(uv) * color, normal);            // its normal (unit, the world's); lit: by the sun, the
//   }                                                   // ambient and the shadows, as the built-in one is
//
// with u_time (seconds: the game's clock while it plays), param(i) (the node's material.params[i], 0..7),
// u_size (its image's pixels), u_texel, tex(uv) (its image; white without one), u_sun (where the sun's light
// goes), shadowed() (0: in shadow .. 1: lit). Straight alpha out: this file premultiplies it.
// Compiled offline: python tools/shaders.py <world folder> (assets/x.frag -> x.frag.spv, x.frag.msl).
layout(location = 0) in vec3 v_normal;
layout(location = 1) in vec2 v_uv;
layout(location = 2) in vec4 v_light;
layout(location = 3) in vec4 v_color;
layout(location = 4) flat in float v_unlit;
layout(location = 0) out vec4 frag_out;
layout(set = 2, binding = 0) uniform sampler2D u_tex;
layout(set = 2, binding = 1) uniform sampler2D u_shadow;
layout(set = 3, binding = 0) uniform Light { vec4 l_sun_dir; vec4 l_sun_color; vec4 l_ambient; vec4 l_shadow; };
layout(set = 3, binding = 1) uniform Material { vec4 m_time; vec4 m_params[2]; vec4 m_size; };   // (rd.h's rd_material_ubo)
#define u_time (m_time.x)
#define u_size (m_size.xy)
#define u_texel (m_size.zw)
#define u_sun (l_sun_dir.xyz)
float param(int i) { return m_params[i / 4][i % 4]; }
vec4 tex(vec2 uv) { return texture(u_tex, uv); }
float shadowed() {
    if (l_shadow.x < 0.5) return 1.0;
    vec3 p = v_light.xyz / v_light.w;
    vec2 uv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    if (uv.x <= 0.0 || uv.x >= 1.0 || uv.y <= 0.0 || uv.y >= 1.0 || p.z >= 1.0) return 1.0;
    float sum = 0.0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++)
            sum += (p.z - l_shadow.z > texture(u_shadow, uv + vec2(x, y) * l_shadow.y).r) ? 0.0 : 1.0;
    return sum / 9.0;
}
vec4 lit(vec4 c, vec3 n) {
    if (v_unlit > 0.5) return c;
    float d = max(dot(n, -l_sun_dir.xyz), 0.0);
    return vec4(c.rgb * (l_ambient.rgb + l_sun_color.rgb * d * shadowed()), c.a);
}
vec4 material(vec2 uv, vec4 color, vec3 normal);
void main() {
    vec4 c = material(v_uv, v_color, normalize(v_normal));
    frag_out = vec4(c.rgb * c.a, c.a);
}
