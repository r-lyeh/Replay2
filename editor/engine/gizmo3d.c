// gizmo3d.c: the 3D transform gizmo's geometry, picking and drags (gizmo3d.h; Replay's editor/tgizmo.h)
#include "gizmo3d.h"
#include <math.h>
#include <string.h>

const float GZ_SNAP_M[4] = { 0.1f, 0.25f, 0.5f, 1 }, GZ_SNAP_DEG[GZ_SNAP_DEGN] = { 3, 5, 6, 12, 15, 18, 24, 30, 36, 45 }, GZ_SNAP_S[4] = { 0.05f, 0.1f, 0.25f, 0.5f }, GZ_SNAP_M2[4] = { 2, 8, 16, 32 };

static float gz__snap(float v, float q) { return floorf(v / q + 0.5f) * q; }
static float gz__clamp(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

bool gz_project(const gz_cam *g, vec3 p, float out[2]) {
    vec3 ndc;
    if (m4_project(g->c.vp, p, &ndc) < 1e-4f) return false;
    float x = ndc.x * g->c.w / 2, y = -ndc.y * g->c.h / 2;
    out[0] = g->m[0] * x + g->m[1] * y + g->m[2];
    out[1] = g->m[3] * x + g->m[4] * y + g->m[5];
    return true;
}

bool gz_ray(const gz_cam *g, float sx, float sy, vec3 *o, vec3 *d) {
    float det = g->m[0] * g->m[4] - g->m[1] * g->m[3];
    if (fabsf(det) < 1e-12f || g->c.w <= 0 || g->c.h <= 0) return false;
    float px = sx - g->m[2], py = sy - g->m[5];
    float x = (g->m[4] * px - g->m[1] * py) / det, y = (-g->m[3] * px + g->m[0] * py) / det;
    float u = x / (g->c.w / 2), v = -y / (g->c.h / 2);
    mat4 inv = m4_inverse(g->c.vp);
    float q[2][4] = { { u, v, 0, 1 }, { u, v, 1, 1 } }, r[2][4] = { { 0 } };
    for (int k = 0; k < 2; k++) for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) r[k][i] += inv.m[j * 4 + i] * q[k][j];
    if (fabsf(r[0][3]) < 1e-12f || fabsf(r[1][3]) < 1e-12f) return false;
    vec3 a = v3(r[0][0] / r[0][3], r[0][1] / r[0][3], r[0][2] / r[0][3]), b = v3(r[1][0] / r[1][3], r[1][1] / r[1][3], r[1][2] / r[1][3]);
    vec3 dd = v3_sub(b, a);
    if (v3_len(dd) < 1e-12f) return false;
    *o = a; *d = v3_norm(dd);
    return true;
}

gz_view gz_view_of(const gz_cam *g, mat4 M, vec3 at, int mode, bool local, float unit) {
    gz_view v;
    memset(&v, 0, sizeof v);
    v.mode = mode; v.unit = unit > 0 ? unit : 1; v.p = at;
    if (!gz_project(g, at, v.o)) return v;
    vec3 O, D;                            // (a step across the view, there: screen units a metre)
    if (!gz_ray(g, v.o[0], v.o[1], &O, &D)) return v;
    float dist = v3_len(v3_sub(at, O)), k = fmaxf(dist * 0.05f, 1e-3f);
    v.dist = dist;
    vec3 side = v3_cross(D, v3(0, 1, 0));
    if (v3_len(side) < 1e-4f) side = v3(1, 0, 0);
    side = v3_norm(side);
    float s[2];
    if (!gz_project(g, v3_add(at, v3_scale(side, k)), s)) return v;
    v.ppm = sqrtf((s[0] - v.o[0]) * (s[0] - v.o[0]) + (s[1] - v.o[1]) * (s[1] - v.o[1])) / k;
    if (v.ppm < 1e-6f) return v;
    v.g = fminf(1, dist * 0.4f * v.ppm / (GZ_RING * v.unit));   // (its rings: never round the eye itself)
    for (int a = 0; a < 3; a++) {
        vec3 ax = v3(a == 0, a == 1, a == 2);
        if (mode == GZ_SCALE || local) {  // (Scale, or Local: its own axes)
            vec3 c = v3(M.m[a * 4], M.m[a * 4 + 1], M.m[a * 4 + 2]);
            if (v3_len(c) > 1e-9f) ax = v3_norm(c);
        }
        v.wax[a] = ax;
        if (!gz_project(g, v3_add(at, v3_scale(ax, k)), s)) continue;
        float dx = s[0] - v.o[0], dy = s[1] - v.o[1], l = sqrtf(dx * dx + dy * dy);
        if (l < 1e-6f) continue;
        v.dir[a][0] = dx / l; v.dir[a][1] = dy / l;
        v.len[a] = fminf(1, l / (v.ppm * k)) * v.g;   // (end-on: shorter)
    }
    v.ok = true;
    return v;
}

int gz_ring(const gz_cam *g, const gz_view *v, int a, float (*pts)[2], bool *front, int n) {
    vec3 u = v->wax[(a + 1) % 3], w = v->wax[(a + 2) % 3], O, D;
    float r = GZ_RING * v->unit * v->g / fmaxf(v->ppm, 1e-6f);   // (the same on screen)
    bool dir = gz_ray(g, v->o[0], v->o[1], &O, &D);   // (the eye, from it: -D)
    int k = 0;
    if (n > GZ_RINGN) n = GZ_RINGN;
    for (int i = 0; i < n; i++) {
        float t = i * 6.2831853f / (n - 1);
        vec3 off = v3_add(v3_scale(u, r * cosf(t)), v3_scale(w, r * sinf(t)));
        if (!gz_project(g, v3_add(v->p, off), pts[k])) continue;
        if (front) front[k] = !dir || -v3_dot(off, D) >= -0.02f * r;
        k++;
    }
    return k;
}

bool gz_plane_at(const gz_view *v, int n, float sx, float sy, float *s, float *t) {
    int a = (n + 1) % 3, b = (n + 2) % 3;
    float L = GZ_LEN * v->unit;
    float ux = v->dir[a][0] * L * v->len[a], uy = v->dir[a][1] * L * v->len[a];
    float wx = v->dir[b][0] * L * v->len[b], wy = v->dir[b][1] * L * v->len[b];
    float det = ux * wy - uy * wx;
    if (fabsf(det) < 0.12f * L * L * v->g * v->g) return false;   // (edge-on)
    float px = sx - v->o[0], py = sy - v->o[1];
    *s = (px * wy - py * wx) / det; *t = (ux * py - uy * px) / det;
    return true;
}

static float gz__seg_d(float px, float py, float ax, float ay, float bx, float by) {
    float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? gz__clamp(((px - ax) * dx + (py - ay) * dy) / l2, 0, 1) : 0;
    float qx = ax + dx * t - px, qy = ay + dy * t - py;
    return sqrtf(qx * qx + qy * qy);
}

int gz_hit(const gz_cam *g, const gz_view *v, float sx, float sy) {
    if (!v->ok) return GZ_NONE;
    float u = v->unit, ox = v->o[0], oy = v->o[1];
    if (v->mode == GZ_ROTATE) {
        float d = sqrtf((sx - ox) * (sx - ox) + (sy - oy) * (sy - oy));
        if (fabsf(d - GZ_RING * GZ_VRING * v->g * u) < 6 * u) return GZ_VIEW;   // (the outer ring)
        float pts[GZ_RINGN][2], bd = 7 * u;
        bool fr[GZ_RINGN];
        int best = GZ_NONE;
        for (int a = 0; a < 3; a++) {
            int n = gz_ring(g, v, a, pts, fr, GZ_RINGN);
            for (int i = 0; i + 1 < n; i++) {
                if (!fr[i] || !fr[i + 1]) continue;   // (the near half only)
                float e = gz__seg_d(sx, sy, pts[i][0], pts[i][1], pts[i + 1][0], pts[i + 1][1]);
                if (e < bd) { bd = e; best = GZ_X + a; }
            }
        }
        return best;
    }
    float hb = ((v->mode == GZ_SCALE ? GZ_SBOX : GZ_BOX) + 3) * u;
    if (fabsf(sx - ox) <= hb && fabsf(sy - oy) <= hb) return GZ_FREE;
    if (v->mode == GZ_MOVE)               // (the plane squares, between two axes)
        for (int n = 0; n < 3; n++) {
            float s, t;
            if (gz_plane_at(v, n, sx, sy, &s, &t) && s >= GZ_P0 && s <= GZ_P1 && t >= GZ_P0 && t <= GZ_P1) return GZ_PX + n;
        }
    int best = GZ_NONE;
    float bd = 7 * u;
    for (int a = 0; a < 3; a++) {
        if (v->len[a] < 0.15f) continue;  // (end-on: not grabbed)
        float L = GZ_LEN * u * v->len[a];
        float d = gz__seg_d(sx, sy, ox, oy, ox + v->dir[a][0] * L, oy + v->dir[a][1] * L);
        if (d < bd) { bd = d; best = GZ_X + a; }
    }
    return best;
}

// the axis through p (unit ax): its point nearest the ray o, d, as how far along it (false: parallel)
static bool gz__along(vec3 p, vec3 ax, vec3 o, vec3 d, float *s) {
    vec3 w0 = v3_sub(p, o);
    float b = v3_dot(ax, d), dd = v3_dot(ax, w0), e = v3_dot(d, w0), den = 1 - b * b;
    if (fabsf(den) < 1e-6f) return false;
    *s = (b * e - dd) / den;
    return true;
}

gz_drag gz_begin(const gz_cam *g, const gz_view *v, int part, float sx, float sy) {
    gz_drag d;
    memset(&d, 0, sizeof d);
    d.part = part; d.mode = v->mode; d.from[0] = sx; d.from[1] = sy; d.p0 = v->p;
    if (!gz_ray(g, sx, sy, &d.o0, &d.d0)) { d.part = GZ_NONE; return d; }
    vec3 O, D;                            // (the outer ring's axis: from it to the eye)
    d.vax = gz_ray(g, v->o[0], v->o[1], &O, &D) ? v3_scale(D, -1) : v3_scale(d.d0, -1);
    if (part >= GZ_X && part <= GZ_Z && !gz__along(d.p0, v->wax[part - GZ_X], d.o0, d.d0, &d.s0)) d.s0 = 0;
    return d;
}

bool gz_change_of(const gz_cam *g, const gz_view *v, const gz_drag *dr, float sx, float sy, bool snap, int snap_i, gz_change *out) {
    memset(out, 0, sizeof *out);
    out->mode = dr->mode; out->factor = 1; out->scale_axis = -1; out->axis = v3(0, 1, 0);
    int si = snap_i < 0 ? 0 : snap_i > 3 ? 3 : snap_i, ri = snap_i < 0 ? 0 : snap_i >= GZ_SNAP_DEGN ? GZ_SNAP_DEGN - 1 : snap_i;   // (turns: their own steps)
    float qm = GZ_SNAP_M[si], qa = GZ_SNAP_DEG[ri] * 3.14159265f / 180, qs = GZ_SNAP_S[si];
    vec3 O, D;
    if (dr->part == GZ_NONE || !gz_ray(g, sx, sy, &O, &D)) return false;
    float mx = sx - dr->from[0], my = sy - dr->from[1];
    if (dr->mode == GZ_MOVE) {
        vec3 dw;
        if (dr->part == GZ_FREE || dr->part >= GZ_PX) {   // (in a plane through where it was: facing the eye, or a square's)
            vec3 n = dr->part >= GZ_PX ? v->wax[dr->part - GZ_PX] : dr->d0;
            float n0 = v3_dot(dr->d0, n), n1 = v3_dot(D, n);
            if (fabsf(n0) < 1e-6f || fabsf(n1) < 1e-6f) return false;
            float t0 = v3_dot(v3_sub(dr->p0, dr->o0), n) / n0, t1 = v3_dot(v3_sub(dr->p0, O), n) / n1;
            if (t1 < 0) return false;     // (the plane behind the eye)
            dw = v3_sub(v3_add(O, v3_scale(D, t1)), v3_add(dr->o0, v3_scale(dr->d0, t0)));
            if (snap) dw = v3(gz__snap(dw.x, qm), gz__snap(dw.y, qm), gz__snap(dw.z, qm));
        } else {                          // (along the axis: its nearest point to each ray)
            vec3 ax = v->wax[dr->part - GZ_X];
            float s1;
            if (!gz__along(dr->p0, ax, O, D, &s1)) return false;
            float ds = s1 - dr->s0;
            if (snap) ds = gz__snap(ds, qm);
            dw = v3_scale(ax, ds);
        }
        out->move = dw;
        return true;
    }
    if (dr->mode == GZ_ROTATE) {
        float a0 = atan2f(dr->from[1] - v->o[1], dr->from[0] - v->o[0]), a1 = atan2f(sy - v->o[1], sx - v->o[0]), ang = a1 - a0;
        while (ang > 3.14159265f) ang -= 6.2831853f;
        while (ang < -3.14159265f) ang += 6.2831853f;
        vec3 wa = dr->part == GZ_VIEW ? dr->vax : v->wax[(dr->part - GZ_X) % 3];
        // (screen y down: the mouse going clockwise is a positive angle; seen with the axis toward the eye, a
        // positive turn goes anticlockwise)
        if (v3_dot(wa, v3_scale(dr->d0, -1)) > 0) ang = -ang;
        if (snap) ang = gz__snap(ang, qa);
        out->axis = v3_norm(wa); out->angle = ang;
        return true;
    }
    float f = 1;                          // (Scale)
    if (dr->part == GZ_FREE) {
        float gl = GZ_LEN * v->unit * fmaxf(v->g, 0.1f);
        f = 1 + (mx - my) / (gl * 2);
    } else {
        int a = (dr->part - GZ_X) % 3;
        float s1;
        out->scale_axis = a; out->axis = v->wax[a];
        if (fabsf(dr->s0) > 1e-5f && gz__along(dr->p0, v->wax[a], O, D, &s1)) f = s1 / dr->s0;   // (exactly along it: the grabbed point stays under the mouse)
        else f = 1 + (mx * v->dir[a][0] + my * v->dir[a][1]) / (GZ_LEN * v->unit * fmaxf(v->g, 0.1f));
    }
    f = fmaxf(f, 0.01f);
    if (snap) f = fmaxf(qs, gz__snap(f, qs));
    out->factor = f;
    return true;
}

static mat4 gz__rodrigues(vec3 a, float ang) {
    float c = cosf(ang), s = sinf(ang), t = 1 - c, x = a.x, y = a.y, z = a.z;
    mat4 m = { { t * x * x + c, t * x * y + s * z, t * x * z - s * y, 0,
                 t * x * y - s * z, t * y * y + c, t * y * z + s * x, 0,
                 t * x * z + s * y, t * y * z - s * x, t * z * z + c, 0, 0, 0, 0, 1 } };
    return m;
}

vec3 gz_angles(mat4 R, vec3 near) {
    // R = Ry Rx Rz (m4_trs): r12 = -sin(rx), r02 / r22 = tan(ry), r10 / r11 = tan(rz)
    float r02 = R.m[8], r12 = R.m[9], r22 = R.m[10], r10 = R.m[1], r11 = R.m[5], r00 = R.m[0], r20 = R.m[2];
    float A[3], B[3], N[3] = { near.x, near.y, near.z };
    A[0] = asinf(gz__clamp(-r12, -1, 1));
    if (fabsf(r12) > 0.99999f) { A[1] = atan2f(-r20, r00); A[2] = 0; }   // (gimbal lock: rx +-90 degrees, all in ry)
    else { A[1] = atan2f(r02, r22); A[2] = atan2f(r10, r11); }
    B[0] = 3.14159265f - A[0]; B[1] = A[1] + 3.14159265f; B[2] = A[2] + 3.14159265f;   // (the same turn, the other way round)
    float da = 0, db = 0;
    for (int k = 0; k < 3; k++) {
        float *X[2] = { A, B };
        for (int q = 0; q < 2; q++) {
            while (X[q][k] - N[k] > 3.14159265f) X[q][k] -= 6.2831853f;
            while (X[q][k] - N[k] < -3.14159265f) X[q][k] += 6.2831853f;
        }
        da += fabsf(A[k] - N[k]); db += fabsf(B[k] - N[k]);
    }
    const float *W = db < da - 1e-4f ? B : A;
    return v3(W[0], W[1], W[2]);
}

void gz_apply(const gz_change *ch, mat4 P, const float from[10], const vec3 *center, float out[10]) {
    memcpy(out, from, sizeof(float) * 10);
    mat4 Pinv = m4_inverse(P);
    vec3 here = m4_point(P, v3(from[0], from[1], from[2]));   // (where it was: the camera's space)
    if (ch->mode == GZ_MOVE) {
        vec3 dp = m4_dir(Pinv, ch->move);
        out[0] += dp.x; out[1] += dp.y; out[2] += dp.z;
        return;
    }
    vec3 there = here;
    if (ch->mode == GZ_ROTATE) {
        vec3 pa = v3_norm(m4_dir(Pinv, ch->axis));   // (the axis in its parent's space)
        mat4 R0 = m4_trs(v3(0, 0, 0), v3(from[3], from[4], from[5]), v3(1, 1, 1));
        vec3 r = gz_angles(m4_mul(gz__rodrigues(pa, ch->angle), R0), v3(from[3], from[4], from[5]));
        out[3] = r.x; out[4] = r.y; out[5] = r.z;
        if (center) there = v3_add(*center, m4_dir(gz__rodrigues(v3_norm(ch->axis), ch->angle), v3_sub(here, *center)));
    } else {
        if (ch->scale_axis < 0) out[6] = (from[6] == 0 ? 1 : from[6]) * ch->factor;
        else out[7 + ch->scale_axis] = (from[7 + ch->scale_axis] == 0 ? 1 : from[7 + ch->scale_axis]) * ch->factor;
        if (center) {
            vec3 d = v3_sub(here, *center);
            if (ch->scale_axis < 0) d = v3_scale(d, ch->factor);
            else { vec3 ax = v3_norm(ch->axis); d = v3_add(d, v3_scale(ax, (ch->factor - 1) * v3_dot(d, ax))); }
            there = v3_add(*center, d);
        }
    }
    if (center) { vec3 q = m4_point(Pinv, there); out[0] = q.x; out[1] = q.y; out[2] = q.z; }
}

int gz_grid(vec3 around, gz_line *out, int cap) {
    enum { N = 12 };
    float cx = floorf(around.x + 0.5f), cz = floorf(around.z + 0.5f);
    int n = 0;
    for (int axis = 0; axis < 2; axis++) for (int i = -N; i <= N; i++) {
        bool major = ((int)(axis ? cz : cx) + i) % 5 == 0;
        bool zline = !axis && fabsf(cx + i) < 0.5f, xline = axis && fabsf(cz + i) < 0.5f;   // (x = 0: the z axis, blue; z = 0: the x axis, red)
        for (int sg = -N; sg < N; sg++) { // (in pieces: the fade, a line partly behind the eye)
            float d = fmaxf(fabsf((float)i), fabsf(sg + 0.5f)) / N;
            int a = (int)((major || zline || xline ? 150 : 70) * (1 - d * d));
            if (a <= 4 || n >= cap) continue;
            gz_line *l = &out[n++];
            if (!axis) { l->a = v3(cx + i, 0, cz + sg); l->b = v3(cx + i, 0, cz + sg + 1); }
            else { l->a = v3(cx + sg, 0, cz + i); l->b = v3(cx + sg + 1, 0, cz + i); }
            uint8_t r = xline ? 235 : zline ? 70 : 255, gg = xline ? 60 : zline ? 120 : 255, b = xline ? 60 : 255;
            l->rgba[0] = r; l->rgba[1] = gg; l->rgba[2] = b; l->rgba[3] = (uint8_t)a;
        }
    }
    return n;
}
