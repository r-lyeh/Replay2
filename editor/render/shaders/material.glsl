// material.glsl: what a material's fragment shader (a world's assets/<name>.frag) is written against. Yours:
//
//   #version 450
//   #extension GL_GOOGLE_include_directive : require
//   #include "material.glsl"
//   vec4 material(vec2 uv, vec4 color) {          // the item's uv (0..1 across its image) and colour (tint)
//       return tex(uv) * color;                   // (straight alpha: this file premultiplies it)
//   }
//
// with u_time (seconds: the game's clock while it plays), param(i) (the node's material.params[i], 0..7),
// u_size (its image's pixels), u_texel (one pixel, in uv), tex(uv) (its image; white for shapes).
// Compiled offline: python tools/shaders.py <world folder> (assets/x.frag -> x.frag.spv, x.frag.msl).
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 0) out vec4 frag_out;
layout(set = 2, binding = 0) uniform sampler2D u_tex;
layout(set = 3, binding = 0) uniform Material { vec4 m_time; vec4 m_params[2]; vec4 m_size; };   // (rd.h's rd_material_ubo)
#define u_time (m_time.x)
#define u_size (m_size.xy)
#define u_texel (m_size.zw)
float param(int i) { return m_params[i / 4][i % 4]; }
vec4 tex(vec2 uv) { return texture(u_tex, uv); }
vec4 material(vec2 uv, vec4 color);
void main() {
    vec4 c = material(v_uv, v_color);
    frag_out = vec4(c.rgb * c.a, c.a);
}
