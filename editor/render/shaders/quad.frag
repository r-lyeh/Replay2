#version 450
// the image (white 1x1 for shapes) times the colour; out premultiplied: blend ONE, ONE_MINUS_SRC_ALPHA
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 0) out vec4 frag;
layout(set = 2, binding = 0) uniform sampler2D u_tex;
void main() {
    vec4 c = texture(u_tex, v_uv) * v_color;
    frag = vec4(c.rgb * c.a, c.a);
}
