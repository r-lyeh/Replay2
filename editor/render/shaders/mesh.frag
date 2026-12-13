#version 450
// a mesh's colour (times its image) lit by the sun (Lambert) and the ambient, in the sun's shadow (a 3x3 PCF of
// the shadow map) or not. Out premultiplied, as the 2D pipeline.
layout(location = 0) in vec3 v_normal;
layout(location = 1) in vec2 v_uv;
layout(location = 2) in vec4 v_light;
layout(location = 3) in vec4 v_color;                 // (the instance's, times the vertex's)
layout(location = 4) flat in float v_unlit;
layout(location = 5) in float v_fade;                 // (foliage far off: dissolved, a pixel here and there)
layout(location = 0) out vec4 frag;
layout(set = 2, binding = 0) uniform sampler2D u_tex;
layout(set = 2, binding = 1) uniform sampler2D u_shadow;
layout(set = 3, binding = 0) uniform Light { vec4 sun_dir; vec4 sun_color; vec4 ambient; vec4 shadow; } l;
                                                     // shadow: x on (1/0), y a texel (1/size), z bias
float lit() {
    if (l.shadow.x < 0.5) return 1.0;
    vec3 p = v_light.xyz / v_light.w;
    vec2 uv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    if (uv.x <= 0.0 || uv.x >= 1.0 || uv.y <= 0.0 || uv.y >= 1.0 || p.z >= 1.0) return 1.0;
    float sum = 0.0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++)
            sum += (p.z - l.shadow.z > texture(u_shadow, uv + vec2(x, y) * l.shadow.y).r) ? 0.0 : 1.0;
    return sum / 9.0;
}
void main() {
    if (v_fade < 1.0 && fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) >= v_fade) discard;
    vec4 base = texture(u_tex, v_uv) * v_color;
    if (base.a < 0.004) discard;                      // (nothing there: no depth either, a cut-out's holes; impostors')
    vec3 rgb = base.rgb;
    if (v_unlit < 0.5) {
        vec3 n = normalize(v_normal);
        float d = max(dot(n, -l.sun_dir.xyz), 0.0);
        rgb = base.rgb * (l.ambient.rgb + l.sun_color.rgb * d * lit());
    }
    frag = vec4(rgb * base.a, base.a);
}
