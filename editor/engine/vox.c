// vox.c: MagicaVoxel's .vox files as meshes (meshes.h's mesh_vox): every model the file's scene shows (its groups, moves,
// turns; hidden ones and hidden layers left out), 0.1 m a voxel (as MagicaVoxel exports them), y up. Only the faces that show,
// those of a colour side by side joined in one; colours in the vertices, flat normals.
//   the format: https://github.com/ephtracy/voxel-model (chunks: SIZE, XYZI, RGBA, nTRN, nGRP, nSHP, LAYR; the rest skipped)
#if defined(_MSC_VER) && !defined(__clang__)
#pragma optimize("gt", on)
#endif
#include "meshes.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { VOX_NODES = 65536, VOX_DEPTH = 64, VOX_SHOWN = 16384 };
typedef struct vox_model { int s[3]; const uint8_t *v; int n; } vox_model;            // v: n voxels, x, y, z, colour each
typedef struct vox_node { char kind; const uint8_t *p, *end; } vox_node;              // kind: T (nTRN), G (nGRP), S (nSHP); p: after its id
typedef struct vox_xf { int r[3][3], t[3]; } vox_xf;
typedef struct vox_file {
    vox_model *m; int nm, capm;
    vox_node *nodes; int nnodes;          // by id
    uint8_t hidden[256];                  // layers
    uint8_t rgba[256][4];
    rd_vtx3 *v; int nv, capv; uint32_t *i; int ni, capi;
    int shown;
} vox_file;
typedef struct vox_in { const uint8_t *p, *end; bool bad; } vox_in;

static int vox__i32(vox_in *in) {
    if (in->end - in->p < 4) { in->bad = true; in->p = in->end; return 0; }
    uint32_t u = (uint32_t)in->p[0] | (uint32_t)in->p[1] << 8 | (uint32_t)in->p[2] << 16 | (uint32_t)in->p[3] << 24;
    in->p += 4;
    return (int)u;
}
// a DICT: key's value into out ("" when it isn't there)
static void vox__dict(vox_in *in, const char *key, char *out, int cap, const char *key2, char *out2, int cap2) {
    if (cap) out[0] = 0;
    if (cap2) out2[0] = 0;
    int n = vox__i32(in);
    for (int i = 0; i < n && !in->bad; i++) {
        const uint8_t *s[2]; int l[2];
        for (int k = 0; k < 2; k++) {
            l[k] = vox__i32(in);
            if (l[k] < 0 || l[k] > in->end - in->p) { in->bad = true; return; }
            s[k] = in->p; in->p += l[k];
        }
        if (cap && (int)strlen(key) == l[0] && !memcmp(key, s[0], (size_t)l[0])) SDL_snprintf(out, (size_t)cap, "%.*s", l[1], (const char *)s[1]);
        if (cap2 && (int)strlen(key2) == l[0] && !memcmp(key2, s[0], (size_t)l[0])) SDL_snprintf(out2, (size_t)cap2, "%.*s", l[1], (const char *)s[1]);
    }
}
static void vox__palette(uint8_t c[256][4]) {   // (a file with none: MagicaVoxel's: 6 x 6 x 6 colours, then reds, greens, blues, greys)
    static const uint8_t ramp[10] = { 0xee, 0xdd, 0xbb, 0xaa, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11 };
    memset(c, 0, 256 * 4);
    for (int i = 1; i < 256; i++) {
        int k = i - 1;
        c[i][3] = 255;
        if (k < 215) { c[i][0] = (uint8_t)(255 - 51 * (k / 36)); c[i][1] = (uint8_t)(255 - 51 * (k / 6 % 6)); c[i][2] = (uint8_t)(255 - 51 * (k % 6)); }
        else { k -= 215; for (int j = 0; j < 3; j++) c[i][j] = k / 10 == 3 || k / 10 == j ? ramp[k % 10] : 0; }
    }
}
static void vox__quad(vox_file *f, const vox_xf *X, bool flip, const float q[4][3], const int n[3], uint8_t colour) {
    if (f->nv + 4 > f->capv) { f->capv = f->capv ? f->capv * 2 : 1024; f->v = realloc(f->v, sizeof *f->v * (size_t)f->capv); }
    if (f->ni + 6 > f->capi) { f->capi = f->capi ? f->capi * 2 : 1536; f->i = realloc(f->i, sizeof *f->i * (size_t)f->capi); }
    float N[3];
    for (int r = 0; r < 3; r++) N[r] = (float)(X->r[r][0] * n[0] + X->r[r][1] * n[1] + X->r[r][2] * n[2]);
    for (int k = 0; k < 4; k++) {
        float P[3];
        for (int r = 0; r < 3; r++) P[r] = X->r[r][0] * q[k][0] + X->r[r][1] * q[k][1] + X->r[r][2] * q[k][2] + X->t[r];
        rd_vtx3 *v = &f->v[f->nv + k];    // (z up there, y up here)
        *v = (rd_vtx3){ { P[0] * 0.1f, P[2] * 0.1f, -P[1] * 0.1f }, { N[0], N[2], -N[1] }, { 0, 0 }, { f->rgba[colour][0], f->rgba[colour][1], f->rgba[colour][2], 255 } };
    }
    static const uint32_t a[2][6] = { { 0, 1, 2, 0, 2, 3 }, { 0, 2, 1, 0, 3, 2 } };
    for (int k = 0; k < 6; k++) f->i[f->ni++] = (uint32_t)f->nv + a[flip][k];
    f->nv += 4;
}
static void vox__mesh(vox_file *f, int mi, const vox_xf *X) {   // a model's faces, where X puts it
    if (mi < 0 || mi >= f->nm) return;
    const vox_model *m = &f->m[mi];
    const int *s = m->s;
    uint8_t *g = calloc((size_t)s[0] * (size_t)s[1] * (size_t)s[2], 1);
    uint8_t mask[256 * 256];
    if (!g) return;
    #define VOX_AT(x, y, z) g[((size_t)(z) * (size_t)s[1] + (size_t)(y)) * (size_t)s[0] + (size_t)(x)]
    for (int i = 0; i < m->n; i++) {
        const uint8_t *v = m->v + i * 4;
        if (v[0] < s[0] && v[1] < s[1] && v[2] < s[2]) VOX_AT(v[0], v[1], v[2]) = v[3];
    }
    int det = X->r[0][0] * (X->r[1][1] * X->r[2][2] - X->r[1][2] * X->r[2][1]) - X->r[0][1] * (X->r[1][0] * X->r[2][2] - X->r[1][2] * X->r[2][0])
            + X->r[0][2] * (X->r[1][0] * X->r[2][1] - X->r[1][1] * X->r[2][0]);
    for (int axis = 0; axis < 3; axis++) for (int side = 0; side < 2; side++) {
        int u = (axis + 1) % 3, v = (axis + 2) % 3, n[3] = { 0, 0, 0 };   // (u x v = axis)
        n[axis] = side ? 1 : -1;
        for (int d = 0; d < s[axis]; d++) {
            bool any = false;
            for (int b = 0; b < s[v]; b++) for (int a = 0; a < s[u]; a++) {
                int p[3], o[3];
                p[axis] = d; p[u] = a; p[v] = b;
                memcpy(o, p, sizeof o);
                o[axis] += n[axis];
                uint8_t c = VOX_AT(p[0], p[1], p[2]);
                if (c && o[axis] >= 0 && o[axis] < s[axis] && VOX_AT(o[0], o[1], o[2])) c = 0;   // (another against it: it doesn't show)
                mask[b * 256 + a] = c;
                any |= c != 0;
            }
            if (!any) continue;
            for (int b = 0; b < s[v]; b++) for (int a = 0; a < s[u];) {
                uint8_t c = mask[b * 256 + a];
                int w = 1, h = 1;
                if (!c) { a++; continue; }
                while (a + w < s[u] && mask[b * 256 + a + w] == c) w++;
                for (; b + h < s[v]; h++) {
                    int k = 0;
                    while (k < w && mask[(b + h) * 256 + a + k] == c) k++;
                    if (k < w) break;
                }
                for (int j = 0; j < h; j++) memset(mask + (b + j) * 256 + a, 0, (size_t)w);
                float q[4][3];
                for (int k = 0; k < 4; k++) {
                    q[k][axis] = (float)(d + side - s[axis] / 2);
                    q[k][u] = (float)(a + (k == 1 || k == 2 ? w : 0) - s[u] / 2);
                    q[k][v] = (float)(b + (k >= 2 ? h : 0) - s[v] / 2);
                }
                vox__quad(f, X, (side == 0) != (det < 0), q, n, c);
                a += w;
            }
        }
    }
    #undef VOX_AT
    free(g);
}
static void vox__visit(vox_file *f, int id, vox_xf X, int depth) {
    if (id < 0 || id >= f->nnodes || !f->nodes[id].kind || depth > VOX_DEPTH || f->shown >= VOX_SHOWN) return;
    vox_in in = { f->nodes[id].p, f->nodes[id].end, false };
    char hid[8], r[16], t[64];
    vox__dict(&in, "_hidden", hid, sizeof hid, "", NULL, 0);
    if (!strcmp(hid, "1")) return;
    if (f->nodes[id].kind == 'T') {
        int child = vox__i32(&in);
        vox__i32(&in);
        int layer = vox__i32(&in), frames = vox__i32(&in);
        if (in.bad || frames < 1 || (layer >= 0 && layer < 256 && f->hidden[layer])) return;
        vox__dict(&in, "_r", r, sizeof r, "_t", t, sizeof t);
        vox_xf L = { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }, { 0, 0, 0 } }, O;
        if (*t) { int a = 0, b = 0, c = 0; if (sscanf(t, "%d %d %d", &a, &b, &c) == 3) { L.t[0] = a; L.t[1] = b; L.t[2] = c; } }
        if (*r) {                         // (a byte: which column each row's 1 is in, and its sign)
            int b = atoi(r), c0 = b & 3, c1 = b >> 2 & 3, c2 = 3 - c0 - c1;
            if (c0 < 3 && c1 < 3 && c0 != c1) {
                memset(L.r, 0, sizeof L.r);
                L.r[0][c0] = b & 16 ? -1 : 1; L.r[1][c1] = b & 32 ? -1 : 1; L.r[2][c2] = b & 64 ? -1 : 1;
            }
        }
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) O.r[i][j] = X.r[i][0] * L.r[0][j] + X.r[i][1] * L.r[1][j] + X.r[i][2] * L.r[2][j];
            O.t[i] = X.r[i][0] * L.t[0] + X.r[i][1] * L.t[1] + X.r[i][2] * L.t[2] + X.t[i];
        }
        vox__visit(f, child, O, depth + 1);
    } else {
        int n = vox__i32(&in);
        if (f->nodes[id].kind == 'S') { if (n > 0) { int mi = vox__i32(&in); if (!in.bad) { f->shown++; vox__mesh(f, mi, &X); } } return; }   // (an animated one: its first)
        for (int i = 0; i < n && !in.bad; i++) { int c = vox__i32(&in); if (!in.bad) vox__visit(f, c, X, depth + 1); }
    }
}
bool mesh_vox(const char *path, mesh_data *out, char *err, int errcap) {
    size_t len = 0;
    uint8_t *file = SDL_LoadFile(path, &len);
    memset(out, 0, sizeof *out);
    if (!file) { SDL_snprintf(err, (size_t)errcap, "%s", SDL_GetError()); return false; }
    if (len < 20 || memcmp(file, "VOX ", 4)) { SDL_free(file); SDL_snprintf(err, (size_t)errcap, "not a .vox file"); return false; }
    static vox_file none;
    vox_file *f = malloc(sizeof *f);
    *f = none;
    vox__palette(f->rgba);
    vox_in in = { file + 20, file + len, false };   // ("VOX ", its version, MAIN's head: its children follow)
    int size[3] = { 0, 0, 0 };
    while (in.end - in.p >= 12) {
        const uint8_t *id = in.p;
        in.p += 4;
        int n = vox__i32(&in), kids = vox__i32(&in);
        if (n < 0 || kids < 0 || n > in.end - in.p) break;
        vox_in c = { in.p, in.p + n, false };
        in.p += n;
        if (!memcmp(id, "SIZE", 4)) { for (int k = 0; k < 3; k++) size[k] = vox__i32(&c); }
        else if (!memcmp(id, "XYZI", 4)) {
            int nv = vox__i32(&c);
            bool ok = !c.bad && nv >= 0 && nv <= (c.end - c.p) / 4;
            for (int k = 0; k < 3; k++) ok = ok && size[k] > 0 && size[k] <= 256;
            if (f->nm == f->capm) { f->capm = f->capm ? f->capm * 2 : 16; f->m = realloc(f->m, sizeof *f->m * (size_t)f->capm); }
            f->m[f->nm++] = ok ? (vox_model){ { size[0], size[1], size[2] }, c.p, nv } : (vox_model){ { 1, 1, 1 }, c.p, 0 };
        } else if (!memcmp(id, "RGBA", 4) && n >= 1024) { for (int k = 0; k < 255; k++) memcpy(f->rgba[k + 1], c.p + k * 4, 4); }   // (the first is colour 1's)
        else if (!memcmp(id, "LAYR", 4)) {
            char hid[8];
            int l = vox__i32(&c);
            vox__dict(&c, "_hidden", hid, sizeof hid, "", NULL, 0);
            if (l >= 0 && l < 256) f->hidden[l] = !strcmp(hid, "1");
        } else if (!memcmp(id, "nTRN", 4) || !memcmp(id, "nGRP", 4) || !memcmp(id, "nSHP", 4)) {
            int nid = vox__i32(&c);
            if (!c.bad && nid >= 0 && nid < VOX_NODES) {
                if (nid >= f->nnodes) {
                    f->nodes = realloc(f->nodes, sizeof *f->nodes * (size_t)(nid + 1));
                    memset(f->nodes + f->nnodes, 0, sizeof *f->nodes * (size_t)(nid + 1 - f->nnodes));
                    f->nnodes = nid + 1;
                }
                f->nodes[nid] = (vox_node){ (char)id[1], c.p, c.end };
            }
        }
    }
    vox_xf X = { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }, { 0, 0, 0 } };
    if (f->nnodes) vox__visit(f, 0, X, 0);
    else if (f->nm) { X.t[2] = f->m[0].s[2] / 2; vox__mesh(f, 0, &X); }   // (an old file: its model on the ground)
    bool ok = f->nv > 0;
    if (ok) {
        out->v = f->v; out->nv = f->nv; out->i = f->i; out->ni = f->ni;
        for (int k = 0; k < 3; k++) { out->lo[k] = 1e30f; out->hi[k] = -1e30f; }
        for (int i = 0; i < out->nv; i++) for (int k = 0; k < 3; k++) {
            if (out->v[i].p[k] < out->lo[k]) out->lo[k] = out->v[i].p[k];
            if (out->v[i].p[k] > out->hi[k]) out->hi[k] = out->v[i].p[k];
        }
    } else { free(f->v); free(f->i); SDL_snprintf(err, (size_t)errcap, "no voxels in it"); }
    free(f->m); free(f->nodes); free(f);
    SDL_free(file);
    return ok;
}
#if defined(_MSC_VER) && !defined(__clang__)
#pragma optimize("", on)
#endif
