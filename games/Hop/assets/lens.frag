#version 450
#extension GL_GOOGLE_include_directive : require
#include "material.glsl"
// hop's lens (objects/hud/lens: a view2d with this material): the picture bulged in the middle (param 0: how
// much), darker towards its edge, and a glint that drifts across it. Compiled: python tools/shaders.py games/hop
vec4 material(vec2 uv, vec4 color) {
    vec2 d = uv - 0.5;
    float r2 = dot(d, d);
    vec4 c = tex(0.5 + d * (1.0 - param(0) * r2)) * color;
    c.rgb *= 1.0 - 0.55 * smoothstep(0.08, 0.5, r2);
    float x = d.x + 0.6 * d.y - 0.35 * sin(u_time * 0.8);
    c.rgb += vec3(0.35) * exp(-x * x * 900.0);
    return c;
}
