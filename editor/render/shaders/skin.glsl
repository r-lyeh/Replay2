// what mesh_skin.vert and shadow_skin.vert share: a vertex posed (its blend shapes, then its joints: meshes.c's mesh_pose, here)
//   an instance's numbers, in Bones from i_flags.z: its joints' matrices (3 rows each), then its shapes' weights (4 a vec4);
//   i_flags.w: how many joints * 256 + how many shapes
//   a_morph: where the vertex's own moves start in Morphs (a position and a normal a shape), or none
#ifdef MSL                                                // (Metal: after the uniform buffer, in one row of numbers)
#define STORAGE(n) layout(std430, set = 0, binding = 1 + n)
#else
#define STORAGE(n) layout(std430, set = 0, binding = n)
#endif
layout(location = 13) in uvec4 a_joint;
layout(location = 14) in vec4 a_weight;
layout(location = 15) in uint a_morph;
STORAGE(0) readonly buffer Bones { vec4 b[]; } bones;
STORAGE(1) readonly buffer Morphs { vec4 d[]; } morphs;
void posed(vec4 flags, inout vec3 p, inout vec3 n) {
    int at = int(flags.z + 0.5), c = int(flags.w + 0.5), nb = c / 256, nm = c - nb * 256;
    if (a_morph != 0xffffffffu)
        for (int k = 0; k < nm; k++) {
            float w = bones.b[at + nb * 3 + k / 4][k & 3];
            if (w == 0.0) continue;
            p += morphs.d[int(a_morph) + k * 2].xyz * w;
            n += morphs.d[int(a_morph) + k * 2 + 1].xyz * w;
        }
    if (nb == 0 || a_weight.x + a_weight.y + a_weight.z + a_weight.w < 1e-4) return;
    vec4 r0 = vec4(0.0), r1 = vec4(0.0), r2 = vec4(0.0);
    for (int k = 0; k < 4; k++) {
        float w = a_weight[k];
        int j = int(a_joint[k]);
        if (w == 0.0 || j >= nb) continue;
        r0 += bones.b[at + j * 3] * w; r1 += bones.b[at + j * 3 + 1] * w; r2 += bones.b[at + j * 3 + 2] * w;
    }
    vec4 q = vec4(p, 1.0);
    p = vec3(dot(r0, q), dot(r1, q), dot(r2, q));
    n = vec3(dot(r0.xyz, n), dot(r1.xyz, n), dot(r2.xyz, n));
}
