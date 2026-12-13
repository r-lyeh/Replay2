// meshes.c: the built-in shapes and OBJ files (see meshes.h)
#if defined(_MSC_VER) && !defined(__clang__)
#pragma optimize("gt", on)                // (a build without /O2 too: these are what a frame waits for)
#endif
#include "meshes.h"
#include "landscape.h"
#include "foliage.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct build { mesh_data m; int capv, capi; } build;

static uint32_t vtx(build *b, float x, float y, float z, float nx, float ny, float nz, float u, float v) {
    if (b->m.nv == b->capv) { b->capv = b->capv ? b->capv * 2 : 256; b->m.v = realloc(b->m.v, sizeof *b->m.v * b->capv); }
    b->m.v[b->m.nv] = (rd_vtx3){ { x, y, z }, { nx, ny, nz }, { u, v }, { 255, 255, 255, 255 } };
    return (uint32_t)b->m.nv++;
}
static void meshes__tri(build *b, uint32_t i0, uint32_t i1, uint32_t i2) {
    if (b->m.ni + 3 > b->capi) { b->capi = b->capi ? b->capi * 2 : 768; b->m.i = realloc(b->m.i, sizeof *b->m.i * b->capi); }
    b->m.i[b->m.ni++] = i0; b->m.i[b->m.ni++] = i1; b->m.i[b->m.ni++] = i2;
}
static void finish(build *b, mesh_data *out) {
    mesh_data *m = &b->m;
    for (int k = 0; k < 3; k++) { m->lo[k] = m->nv ? 1e30f : 0; m->hi[k] = m->nv ? -1e30f : 0; }
    for (int j = 0; j < m->nv; j++)
        for (int k = 0; k < 3; k++) { m->lo[k] = fminf(m->lo[k], m->v[j].p[k]); m->hi[k] = fmaxf(m->hi[k], m->v[j].p[k]); }
    *out = *m;
}

static void meshes__cube(build *b) {
    static const float f[6][3][3] = {     // a face: its normal, its u axis, its v axis (counter-clockwise from outside)
        { { 1, 0, 0 }, { 0, 0, -1 }, { 0, -1, 0 } }, { { -1, 0, 0 }, { 0, 0, 1 }, { 0, -1, 0 } },
        { { 0, 1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } },   { { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, -1 } },
        { { 0, 0, 1 }, { 1, 0, 0 }, { 0, -1, 0 } },  { { 0, 0, -1 }, { -1, 0, 0 }, { 0, -1, 0 } },
    };
    for (int i = 0; i < 6; i++) {
        const float *n = f[i][0], *u = f[i][1], *v = f[i][2];
        uint32_t q[4];
        for (int c = 0; c < 4; c++) {
            float su = (c == 1 || c == 2) ? 0.5f : -0.5f, sv = (c >= 2) ? 0.5f : -0.5f;
            q[c] = vtx(b, n[0] * 0.5f + u[0] * su + v[0] * sv, n[1] * 0.5f + u[1] * su + v[1] * sv, n[2] * 0.5f + u[2] * su + v[2] * sv,
                       n[0], n[1], n[2], su + 0.5f, sv + 0.5f);
        }
        meshes__tri(b, q[0], q[2], q[1]); meshes__tri(b, q[0], q[3], q[2]);
    }
}
static void plane(build *b) {
    uint32_t a = vtx(b, -0.5f, 0, -0.5f, 0, 1, 0, 0, 0), c = vtx(b, 0.5f, 0, -0.5f, 0, 1, 0, 1, 0);
    uint32_t d = vtx(b, 0.5f, 0, 0.5f, 0, 1, 0, 1, 1), e = vtx(b, -0.5f, 0, 0.5f, 0, 1, 0, 0, 1);
    meshes__tri(b, a, d, c); meshes__tri(b, a, e, d);
}
// a surface of revolution about y: a profile of (radius, y, normal r, normal y) points, rings of seg
static void lathe(build *b, const float (*p)[4], int np, int seg) {
    uint32_t base = (uint32_t)b->m.nv;
    for (int i = 0; i < np; i++)
        for (int s = 0; s <= seg; s++) {
            float a = 6.2831853f * s / seg, ca = cosf(a), sa = sinf(a);
            vtx(b, p[i][0] * ca, p[i][1], -p[i][0] * sa, p[i][2] * ca, p[i][3], -p[i][2] * sa, (float)s / seg, (float)i / (np - 1));
        }
    for (int i = 0; i + 1 < np; i++)
        for (int s = 0; s < seg; s++) {
            uint32_t a = base + i * (seg + 1) + s, c = a + 1, d = a + seg + 1, e = d + 1;
            if (p[i][0] == 0 && p[i + 1][0] == 0) continue;
            meshes__tri(b, a, d, e); meshes__tri(b, a, e, c);   // (a ring's top (i + 1) is above: counter-clockwise from outside)
        }
}
static void sphere(build *b, float r, float cy0, float cy1, int rings, int seg) {   // (a capsule: two halves apart)
    float (*p)[4] = malloc(sizeof *p * (rings + 2));
    int n = 0;
    for (int i = 0; i <= rings; i++) {
        float t = -1.5707963f + 3.14159265f * i / rings, y = sinf(t), c = cosf(t);
        if (i == rings / 2 && cy0 != cy1) {   // the middle: the two halves joined by a straight side
            p[n][0] = r * c; p[n][1] = cy0 + r * y; p[n][2] = c; p[n][3] = y; n++;
            p[n][0] = r * c; p[n][1] = cy1 + r * y; p[n][2] = c; p[n][3] = y; n++;
            continue;
        }
        float cy = i < rings / 2 ? cy0 : cy1;
        p[n][0] = i == 0 || i == rings ? 0 : r * c; p[n][1] = cy + r * y; p[n][2] = c; p[n][3] = y; n++;
    }
    lathe(b, (const float (*)[4])p, n, seg);
    free(p);
}
static void disc(build *b, float r, float y, float ny, int seg) {
    uint32_t c = vtx(b, 0, y, 0, 0, ny, 0, 0.5f, 0.5f), first = (uint32_t)b->m.nv;
    for (int s = 0; s <= seg; s++) {
        float a = 6.2831853f * s / seg;
        vtx(b, r * cosf(a), y, -r * sinf(a), 0, ny, 0, 0.5f + 0.5f * cosf(a), 0.5f - 0.5f * sinf(a));
    }
    for (int s = 0; s < seg; s++) { if (ny > 0) meshes__tri(b, c, first + s, first + s + 1); else meshes__tri(b, c, first + s + 1, first + s); }
}
static void torus(build *b, float R, float r, int seg, int sides) {
    uint32_t base = (uint32_t)b->m.nv;
    for (int i = 0; i <= seg; i++) {
        float a = 6.2831853f * i / seg, ca = cosf(a), sa = sinf(a);
        for (int j = 0; j <= sides; j++) {
            float t = 6.2831853f * j / sides, ct = cosf(t), st = sinf(t);
            vtx(b, (R + r * ct) * ca, r * st, -(R + r * ct) * sa, ct * ca, st, -ct * sa, (float)i / seg, (float)j / sides);
        }
    }
    for (int i = 0; i < seg; i++)
        for (int j = 0; j < sides; j++) {
            uint32_t a = base + i * (sides + 1) + j, c = a + sides + 1;
            meshes__tri(b, a, c, c + 1); meshes__tri(b, a, c + 1, a + 1);
        }
}

static const char *meshes__names = "cube, sphere, cylinder, cone, capsule, torus, triangle, plane, tree, pine, bush, grass (:2.. a variant)";
const char *mesh_builtin_names(void) { return meshes__names; }

bool mesh_builtin(const char *name, mesh_data *out) {
    build b = { 0 };
    memset(out, 0, sizeof *out);
    if (!strcmp(name, "cube")) meshes__cube(&b);
    else if (!strcmp(name, "plane")) plane(&b);
    else if (!strcmp(name, "sphere")) sphere(&b, 0.5f, 0, 0, 16, 24);
    else if (!strcmp(name, "capsule")) sphere(&b, 0.25f, -0.25f, 0.25f, 16, 24);
    else if (!strcmp(name, "torus")) torus(&b, 0.35f, 0.15f, 32, 16);
    else if (!strcmp(name, "cylinder")) {
        const float p[2][4] = { { 0.5f, -0.5f, 1, 0 }, { 0.5f, 0.5f, 1, 0 } };
        lathe(&b, p, 2, 24);
        disc(&b, 0.5f, 0.5f, 1, 24); disc(&b, 0.5f, -0.5f, -1, 24);
    } else if (!strcmp(name, "cone")) {
        float k = 1 / sqrtf(1.25f);           // the side's normal: (1, 0.5) normalised
        const float p[2][4] = { { 0.5f, -0.5f, k, 0.5f * k }, { 0, 0.5f, k, 0.5f * k } };
        lathe(&b, p, 2, 24);
        b.m.ni = 0;                           // (the apex ring is a point: one triangle a segment)
        for (int s = 0; s < 24; s++) meshes__tri(&b, (uint32_t)s, (uint32_t)(25 + s), (uint32_t)(s + 1));
        disc(&b, 0.5f, -0.5f, -1, 24);
    } else if (!strcmp(name, "triangle")) {
        uint32_t a = vtx(&b, -0.5f, -0.433f, 0, 0, 0, 1, 0, 1), c = vtx(&b, 0.5f, -0.433f, 0, 0, 0, 1, 1, 1), d = vtx(&b, 0, 0.433f, 0, 0, 0, 1, 0.5f, 0);
        meshes__tri(&b, a, c, d);
    } else {                              // a plant (foliage.c's): "pine:2"; flat shaded, its colours the vertices'
        float pos[256][9], col[256][3];
        int nt = fol_plant(name, pos, col, 256);
        if (!nt) return false;
        for (int t = 0; t < nt; t++) {
            float *a = pos[t], *bb = pos[t] + 3, *c = pos[t] + 6;
            float e1[3] = { bb[0] - a[0], bb[1] - a[1], bb[2] - a[2] }, e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
            float nx = e1[1] * e2[2] - e1[2] * e2[1], ny = e1[2] * e2[0] - e1[0] * e2[2], nz = e1[0] * e2[1] - e1[1] * e2[0];
            float l = sqrtf(nx * nx + ny * ny + nz * nz);
            if (l > 0) { nx /= l; ny /= l; nz /= l; }
            uint32_t q[3];
            for (int k = 0; k < 3; k++) {
                q[k] = vtx(&b, pos[t][k * 3], pos[t][k * 3 + 1], pos[t][k * 3 + 2], nx, ny, nz, 0, 0);
                for (int j = 0; j < 3; j++) b.m.v[q[k]].rgba[j] = (uint8_t)(col[t][j] * 255);
            }
            meshes__tri(&b, q[0], q[1], q[2]);
        }
    }
    finish(&b, out);
    return true;
}

// ---- OBJ -------------------------------------------------------------------------------------------------

typedef struct fl { float *f; int n, cap; } fl;
static void push(fl *l, float x) { if (l->n == l->cap) { l->cap = l->cap ? l->cap * 2 : 384; l->f = realloc(l->f, sizeof *l->f * l->cap); } l->f[l->n++] = x; }

static int fix(long i, int count) { return (int)(i < 0 ? count + i : i - 1); }   // (OBJ: 1-based; negative: from the end)

bool mesh_obj(const char *text, mesh_data *out, char *err, int errcap) {
    fl P = { 0 }, T = { 0 }, N = { 0 };
    build b = { 0 };
    bool flat = false, ok = true;
    int line = 0;
    memset(out, 0, sizeof *out);
    for (const char *s = text; s && *s && ok;) {
        const char *e = s;
        while (*e && *e != '\n') e++;
        line++;
        while (s < e && (*s == ' ' || *s == '\t')) s++;
        char buf[1024];
        size_t len = (size_t)(e - s) < sizeof buf - 1 ? (size_t)(e - s) : sizeof buf - 1;
        memcpy(buf, s, len); buf[len] = 0;
        if (len && buf[len - 1] == '\r') buf[--len] = 0;
        float x, y, z;
        if (buf[0] == 'v' && buf[1] == ' ') { if (sscanf(buf + 2, "%f %f %f", &x, &y, &z) == 3) { push(&P, x); push(&P, y); push(&P, z); } else ok = false; }
        else if (buf[0] == 'v' && buf[1] == 't') { y = 0; if (sscanf(buf + 3, "%f %f", &x, &y) >= 1) { push(&T, x); push(&T, 1 - y); } else ok = false; }
        else if (buf[0] == 'v' && buf[1] == 'n') { if (sscanf(buf + 3, "%f %f %f", &x, &y, &z) == 3) { push(&N, x); push(&N, y); push(&N, z); } else ok = false; }
        else if (buf[0] == 'f' && buf[1] == ' ') {
            uint32_t idx[64];
            int n = 0;
            char *p = buf + 2;
            while (*p && n < 64) {
                while (*p == ' ' || *p == '\t') p++;
                if (!*p) break;
                long vi = strtol(p, &p, 10), ti = 0, ni = 0;
                if (*p == '/') { p++; if (*p != '/') ti = strtol(p, &p, 10); if (*p == '/') { p++; ni = strtol(p, &p, 10); } }
                while (*p && *p != ' ' && *p != '\t') p++;
                int a = fix(vi, P.n / 3), t = ti ? fix(ti, T.n / 2) : -1, nn = ni ? fix(ni, N.n / 3) : -1;
                if (!vi || a < 0 || a >= P.n / 3 || t >= T.n / 2 || nn >= N.n / 3) { ok = false; break; }
                if (nn < 0) flat = true;
                idx[n++] = vtx(&b, P.f[a * 3], P.f[a * 3 + 1], P.f[a * 3 + 2], nn >= 0 ? N.f[nn * 3] : 0, nn >= 0 ? N.f[nn * 3 + 1] : 0, nn >= 0 ? N.f[nn * 3 + 2] : 0,
                               t >= 0 ? T.f[t * 2] : 0, t >= 0 ? T.f[t * 2 + 1] : 0);
            }
            if (ok && n < 3) ok = false;
            for (int k = 1; ok && k + 1 < n; k++) meshes__tri(&b, idx[0], idx[k], idx[k + 1]);
        }
        if (!ok && err) snprintf(err, errcap, "line %d: %.60s", line, buf);
        s = *e ? e + 1 : e;
    }
    free(P.f); free(T.f); free(N.f);
    if (ok && !b.m.ni) { ok = false; if (err) snprintf(err, errcap, "no faces"); }
    if (!ok) { mesh_data_free(&b.m); return false; }
    if (flat)                             // no normals: each triangle's own (its vertices are its own: none shared)
        for (int k = 0; k + 2 < b.m.ni; k += 3) {
            rd_vtx3 *a = &b.m.v[b.m.i[k]], *c = &b.m.v[b.m.i[k + 1]], *d = &b.m.v[b.m.i[k + 2]];
            float u[3], v[3], n[3];
            for (int j = 0; j < 3; j++) { u[j] = c->p[j] - a->p[j]; v[j] = d->p[j] - a->p[j]; }
            n[0] = u[1] * v[2] - u[2] * v[1]; n[1] = u[2] * v[0] - u[0] * v[2]; n[2] = u[0] * v[1] - u[1] * v[0];
            float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (l > 0) for (int j = 0; j < 3; j++) n[j] /= l;
            rd_vtx3 *t3[3] = { a, c, d };
            for (int q = 0; q < 3; q++) if (!t3[q]->n[0] && !t3[q]->n[1] && !t3[q]->n[2]) memcpy(t3[q]->n, n, sizeof n);
        }
    finish(&b, out);
    return true;
}

// ---- glTF 2.0 (.gltf, .glb: editor/engine/3rd/cgltf) -----------------------------------------------------------------
#include "3rd/cgltf/cgltf.h"
#include <SDL3/SDL.h>
#include "image.h"

// a material's base colour picture, as RGBA (a PNG: in the file, or beside it); false: none or not a PNG
static bool gltf_image(cgltf_image *img, const char *path, mesh_data *out, char *note, int notecap) {
    SDL_Surface *s = NULL;
    if (img->buffer_view && img->buffer_view->buffer->data) {
        const uint8_t *p = (const uint8_t *)img->buffer_view->buffer->data + img->buffer_view->offset;
        s = image_surface_mem(p, img->buffer_view->size);   // (any picture image.h reads)
    } else if (img->uri && strncmp(img->uri, "data:", 5)) {
        char file[1400];
        SDL_strlcpy(file, path, sizeof file);
        char *slash = strrchr(file, '/'), *bs = strrchr(file, '\\');
        if (bs > slash) slash = bs;
        if (slash) slash[1] = 0; else file[0] = 0;
        SDL_strlcat(file, img->uri, sizeof file);
        cgltf_decode_uri(file + (slash ? (slash - file) + 1 : 0));
        s = image_surface(file);
    }
    SDL_Surface *r = s ? SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32) : NULL;
    SDL_DestroySurface(s);
    if (!r) { if (note) snprintf(note, notecap, "its picture isn't one it can read: drawn without it"); return false; }
    out->tex = malloc((size_t)r->w * r->h * 4);
    for (int y = 0; y < r->h; y++) memcpy(out->tex + (size_t)y * r->w * 4, (uint8_t *)r->pixels + (size_t)y * r->pitch, (size_t)r->w * 4);
    out->tw = r->w; out->th = r->h;
    SDL_DestroySurface(r);
    return true;
}

static void animlist(mesh_anim *A, const char *file, float fps);
// ---- animation's data -----------------------------------------------------------------------------------------
static mesh_anim *anim_new(void) { return calloc(1, sizeof(mesh_anim)); }
static void anim_free(mesh_anim *A) {
    if (!A) return;
    free(A->jnt); free(A->wgt); free(A->joints); free(A->ibm); free(A->bind_joint);
    for (int c = 0; c < A->nclips; c++) {
        for (int k = 0; k < A->clips[c].nchan; k++) { free(A->clips[c].chan[k].times); free(A->clips[c].chan[k].vals); }
        free(A->clips[c].chan);
    }
    free(A->clips);
    for (int k = 0; k < A->nmorphs; k++) { free(A->morphs[k].dpos); free(A->morphs[k].dnrm); }
    free(A->morphs);
    free(A);
}
static void m4_ident(float o[16]) { memset(o, 0, sizeof(float) * 16); o[0] = o[5] = o[10] = o[15] = 1; }
static void note_add(char *note, int cap, const char *text) {
    if (!note || cap <= 0) return;
    size_t l = strlen(note);
    if ((int)l < cap) snprintf(note + l, (size_t)(cap - (int)l), "%s%s", l ? "; " : "", text);
}

// a glTF skin: its joints (parents among them, the rest pose, inverse bind matrices; a bind a joint)
static void gltf_skeleton(mesh_anim *A, cgltf_skin *skin, int nv) {
    int n = (int)(skin->joints_count < 255 ? skin->joints_count : 255);
    A->joints = calloc((size_t)n, sizeof *A->joints);
    A->ibm = calloc((size_t)n * 16, sizeof(float));
    A->bind_joint = calloc((size_t)n, sizeof(int));
    A->jnt = calloc((size_t)nv * 4, sizeof(uint16_t));
    A->wgt = calloc((size_t)nv * 4, sizeof(float));
    if (!A->joints || !A->ibm || !A->bind_joint || !A->jnt || !A->wgt) return;
    A->njoints = A->nbinds = n;
    for (int j = 0; j < n; j++) {
        cgltf_node *nd = skin->joints[j];
        mesh_joint *J = &A->joints[j];
        A->bind_joint[j] = j;
        J->parent = -1;
        for (int k = 0; k < n; k++) if (nd->parent && skin->joints[k] == nd->parent) J->parent = k;
        m4_ident(J->base);
        if (J->parent < 0 && nd->parent) cgltf_node_transform_world(nd->parent, J->base);
        J->r[3] = 1; J->s[0] = J->s[1] = J->s[2] = 1;
        if (nd->has_translation) memcpy(J->t, nd->translation, 12);
        if (nd->has_rotation) memcpy(J->r, nd->rotation, 16);
        if (nd->has_scale) memcpy(J->s, nd->scale, 12);
        J->has_matrix = nd->has_matrix;
        if (nd->has_matrix) memcpy(J->matrix, nd->matrix, 64);
        SDL_strlcpy(J->name, nd->name ? nd->name : "", sizeof J->name);
        float *I = &A->ibm[j * 16];
        m4_ident(I);
        if (skin->inverse_bind_matrices) cgltf_accessor_read_float(skin->inverse_bind_matrices, (cgltf_size)j, I, 16);
    }
}
// its clips: channels on the skin's joints (translation, rotation, scale) and on the morphs' nodes (weights)
static void gltf_clips(mesh_anim *A, cgltf_data *d, cgltf_skin *skin, cgltf_node **mnode, const int *mtarget, const int *mntg) {
    if (!d->animations_count || (!A->njoints && !A->nmorphs)) return;
    A->clips = calloc(d->animations_count, sizeof *A->clips);
    for (cgltf_size a = 0; A->clips && a < d->animations_count; a++) {
        cgltf_animation *an = &d->animations[a];
        mesh_clip *C = &A->clips[A->nclips];
        C->src = -1;
        int cap = (int)an->channels_count + A->nmorphs + 1;
        C->chan = calloc((size_t)cap, sizeof *C->chan);
        if (!C->chan) continue;
        if (an->name) SDL_strlcpy(C->name, an->name, sizeof C->name); else snprintf(C->name, sizeof C->name, "clip %d", (int)a + 1);
        for (cgltf_size c = 0; c < an->channels_count; c++) {
            cgltf_animation_channel *ch = &an->channels[c];
            cgltf_animation_sampler *sa = ch->sampler;
            if (!sa || !sa->input || !sa->output || !sa->input->count) continue;
            int keys = (int)sa->input->count;
            bool cubic = sa->interpolation == cgltf_interpolation_type_cubic_spline;
            if (ch->target_path == cgltf_animation_path_type_weights) {   // (a node's morph weights: each key holds all its targets')
                for (int k = 0; k < A->nmorphs && C->nchan < cap; k++) {
                    if (mnode[k] != ch->target_node) continue;
                    mesh_chan *K = &C->chan[C->nchan];
                    K->times = malloc(sizeof(float) * (size_t)keys); K->vals = malloc(sizeof(float) * (size_t)keys);
                    if (!K->times || !K->vals) { free(K->times); free(K->vals); K->times = K->vals = NULL; continue; }
                    for (int f = 0; f < keys; f++) {
                        cgltf_accessor_read_float(sa->input, (cgltf_size)f, &K->times[f], 1);
                        cgltf_accessor_read_float(sa->output, (cgltf_size)((cubic ? f * 3 + 1 : f) * mntg[k] + mtarget[k]), &K->vals[f], 1);
                    }
                    K->joint = k; K->path = 3; K->n = keys; K->step = sa->interpolation == cgltf_interpolation_type_step;
                    if (K->times[keys - 1] > C->duration) C->duration = K->times[keys - 1];
                    C->nchan++;
                }
                continue;
            }
            int path = ch->target_path == cgltf_animation_path_type_translation ? 0 : ch->target_path == cgltf_animation_path_type_rotation ? 1 :
                       ch->target_path == cgltf_animation_path_type_scale ? 2 : -1;
            int joint = -1;
            for (int k = 0; skin && k < A->njoints; k++) if (skin->joints[k] == ch->target_node) joint = k;
            if (path < 0 || joint < 0 || C->nchan >= cap) continue;   // (other nodes: not yet)
            int comp = path == 1 ? 4 : 3;
            mesh_chan *K = &C->chan[C->nchan];
            K->times = malloc(sizeof(float) * (size_t)keys); K->vals = malloc(sizeof(float) * (size_t)keys * comp);
            if (!K->times || !K->vals) { free(K->times); free(K->vals); K->times = K->vals = NULL; continue; }
            for (int k = 0; k < keys; k++) {
                cgltf_accessor_read_float(sa->input, (cgltf_size)k, &K->times[k], 1);
                cgltf_accessor_read_float(sa->output, (cgltf_size)(cubic ? k * 3 + 1 : k), &K->vals[k * comp], (cgltf_size)comp);   // (cubic: its value, as linear)
            }
            K->joint = joint; K->path = path; K->n = keys; K->step = sa->interpolation == cgltf_interpolation_type_step;
            if (K->times[keys - 1] > C->duration) C->duration = K->times[keys - 1];
            C->nchan++;
        }
        A->nclips++;
    }
}

bool mesh_gltf(const char *path, mesh_data *out, char *err, int errcap, char *note, int notecap) {
    memset(out, 0, sizeof *out);
    if (note && notecap) note[0] = 0;
    cgltf_options opt = { 0 };
    cgltf_data *d = NULL;
    if (cgltf_parse_file(&opt, path, &d) != cgltf_result_success) { snprintf(err, errcap, "not a glTF file"); return false; }
    if (cgltf_load_buffers(&opt, d, path) != cgltf_result_success) { snprintf(err, errcap, "its buffers can't be read"); cgltf_free(d); return false; }
    build b = { 0 };
    cgltf_image *pic = NULL;              // (the one base colour picture, if every textured part has the same)
    bool pics_differ = false;
    // animation: the first skin a mesh node has (its nodes' vertices stay in bind space), every node's morph targets
    int total = 0, ntg_all = 0;
    cgltf_skin *skin = NULL;
    for (cgltf_size k = 0; k < d->nodes_count; k++) {
        cgltf_node *nd = &d->nodes[k];
        if (!nd->mesh) continue;
        if (!skin && nd->skin && nd->skin->joints_count) skin = nd->skin;
        int t = 0;
        for (cgltf_size p = 0; p < nd->mesh->primitives_count; p++) {
            cgltf_primitive *pr = &nd->mesh->primitives[p];
            if ((int)pr->targets_count > t) t = (int)pr->targets_count;
            if (pr->type != cgltf_primitive_type_triangles) continue;
            for (cgltf_size a = 0; a < pr->attributes_count; a++) if (pr->attributes[a].type == cgltf_attribute_type_position) total += (int)pr->attributes[a].data->count;
        }
        ntg_all += t;
    }
    if (ntg_all > 256) ntg_all = 256;
    mesh_anim *A = skin || ntg_all ? anim_new() : NULL;
    if (A && skin) gltf_skeleton(A, skin, total);
    cgltf_node **mnode = ntg_all ? calloc((size_t)ntg_all, sizeof *mnode) : NULL;
    int *mtarget = ntg_all ? calloc((size_t)ntg_all, sizeof(int)) : NULL, *mntg = ntg_all ? calloc((size_t)ntg_all, sizeof(int)) : NULL;
    if (A && ntg_all && mnode && mtarget && mntg) A->morphs = calloc((size_t)ntg_all, sizeof *A->morphs);
    for (cgltf_size k = 0; k < d->nodes_count; k++) {   // every mesh where its node puts it (the scene's pose)
        cgltf_node *nd = &d->nodes[k];
        if (!nd->mesh) continue;
        bool skinned = skin && nd->skin == skin && A && A->jnt;
        float W[16], N[9];
        cgltf_node_transform_world(nd, W);
        if (skinned) m4_ident(W);         // (glTF: a skinned mesh's own node transform is ignored)
        for (int c = 0; c < 3; c++) for (int r = 0; r < 3; r++) N[c * 3 + r] = W[c * 4 + r];   // (the normals: by the matrix's 3x3; not sheared)
        cgltf_mesh *me = nd->mesh;
        int ntg = 0, node_nv = 0, mo0 = A ? A->nmorphs : 0;
        for (cgltf_size p = 0; p < me->primitives_count; p++) {
            cgltf_primitive *pr = &me->primitives[p];
            if (pr->type != cgltf_primitive_type_triangles) continue;
            if ((int)pr->targets_count > ntg) ntg = (int)pr->targets_count;
            for (cgltf_size a = 0; a < pr->attributes_count; a++) if (pr->attributes[a].type == cgltf_attribute_type_position) node_nv += (int)pr->attributes[a].data->count;
        }
        if (!A || !A->morphs || A->nmorphs + ntg > ntg_all) ntg = 0;
        for (int t = 0; t < ntg; t++) {   // (its targets: named by the mesh's extras "targetNames", else "<mesh> <n>")
            mesh_morph *M = &A->morphs[A->nmorphs];
            if ((size_t)t < me->target_names_count && me->target_names[t]) SDL_strlcpy(M->name, me->target_names[t], sizeof M->name);
            else snprintf(M->name, sizeof M->name, "%s %d", me->name ? me->name : "morph", t + 1);
            M->first = b.m.nv; M->count = node_nv;
            M->def = (size_t)t < me->weights_count ? me->weights[t] : 0;
            M->dpos = calloc((size_t)node_nv * 3, sizeof(float)); M->dnrm = calloc((size_t)node_nv * 3, sizeof(float));
            mnode[A->nmorphs] = nd; mtarget[A->nmorphs] = t; mntg[A->nmorphs] = ntg;
            A->nmorphs++;
        }
        for (cgltf_size p = 0; p < me->primitives_count; p++) {
            cgltf_primitive *pr = &me->primitives[p];
            if (pr->type != cgltf_primitive_type_triangles) continue;
            cgltf_accessor *pa = NULL, *na = NULL, *ta = NULL, *ca = NULL, *ja = NULL, *wa = NULL;
            for (cgltf_size a = 0; a < pr->attributes_count; a++) {
                cgltf_attribute *at = &pr->attributes[a];
                if (at->type == cgltf_attribute_type_position) pa = at->data;
                else if (at->type == cgltf_attribute_type_normal) na = at->data;
                else if (at->type == cgltf_attribute_type_texcoord && at->index == 0) ta = at->data;
                else if (at->type == cgltf_attribute_type_color && at->index == 0) ca = at->data;
                else if (at->type == cgltf_attribute_type_joints && at->index == 0) ja = at->data;
                else if (at->type == cgltf_attribute_type_weights && at->index == 0) wa = at->data;
            }
            if (!pa) continue;
            float base[4] = { 1, 1, 1, 1 };
            if (pr->material && pr->material->has_pbr_metallic_roughness) {
                memcpy(base, pr->material->pbr_metallic_roughness.base_color_factor, sizeof base);
                cgltf_texture *t = pr->material->pbr_metallic_roughness.base_color_texture.texture;
                if (t && t->image) { if (pic && pic != t->image) pics_differ = true; pic = t->image; }
            }
            uint32_t first = (uint32_t)b.m.nv;
            for (cgltf_size v = 0; v < pa->count; v++) {
                float P[3] = { 0 }, Nn[3] = { 0, 1, 0 }, T[2] = { 0 }, C[4] = { 1, 1, 1, 1 };
                cgltf_accessor_read_float(pa, v, P, 3);
                if (na) cgltf_accessor_read_float(na, v, Nn, 3);
                if (ta) cgltf_accessor_read_float(ta, v, T, 2);   // (glTF's uv: top-down already)
                if (ca) cgltf_accessor_read_float(ca, v, C, ca->type == cgltf_type_vec3 ? 3 : 4);
                float wp[3], wn[3];
                for (int r = 0; r < 3; r++) {
                    wp[r] = W[r] * P[0] + W[4 + r] * P[1] + W[8 + r] * P[2] + W[12 + r];
                    wn[r] = N[r] * Nn[0] + N[3 + r] * Nn[1] + N[6 + r] * Nn[2];
                }
                float l = sqrtf(wn[0] * wn[0] + wn[1] * wn[1] + wn[2] * wn[2]);
                if (l > 0) for (int r = 0; r < 3; r++) wn[r] /= l;
                uint32_t i = vtx(&b, wp[0], wp[1], wp[2], wn[0], wn[1], wn[2], T[0], T[1]);
                for (int c = 0; c < 4; c++) { float x = C[c] * base[c]; b.m.v[i].rgba[c] = (uint8_t)(x <= 0 ? 0 : x >= 1 ? 255 : x * 255 + 0.5f); }
                for (int t = 0; t < ntg && (size_t)t < pr->targets_count; t++) {   // (its offsets in each target, placed as the vertex is)
                    mesh_morph *M = &A->morphs[mo0 + t];
                    int at = (int)i - M->first;
                    if (at < 0 || at >= M->count || !M->dpos) continue;
                    cgltf_morph_target *tg = &pr->targets[t];
                    for (cgltf_size q = 0; q < tg->attributes_count; q++) {
                        float d3[3] = { 0 };
                        cgltf_attribute *ta2 = &tg->attributes[q];
                        if (ta2->type != cgltf_attribute_type_position && ta2->type != cgltf_attribute_type_normal) continue;
                        cgltf_accessor_read_float(ta2->data, v, d3, 3);
                        float *D = ta2->type == cgltf_attribute_type_position ? M->dpos : M->dnrm;
                        if (!D) continue;
                        for (int r = 0; r < 3; r++) D[at * 3 + r] = ta2->type == cgltf_attribute_type_position ? W[r] * d3[0] + W[4 + r] * d3[1] + W[8 + r] * d3[2]
                                                                                                          : N[r] * d3[0] + N[3 + r] * d3[1] + N[6 + r] * d3[2];
                    }
                }
                if (skinned && ja && wa && (int)i < total) {   // (else: weights 0, it stays as it is)
                    cgltf_uint j4[4] = { 0 };
                    float w4[4] = { 0 };
                    cgltf_accessor_read_uint(ja, v, j4, 4);
                    cgltf_accessor_read_float(wa, v, w4, 4);
                    float sum = w4[0] + w4[1] + w4[2] + w4[3];
                    for (int r = 0; r < 4; r++) {
                        A->jnt[i * 4 + r] = (uint16_t)(j4[r] < (cgltf_uint)A->njoints ? j4[r] : 0);
                        A->wgt[i * 4 + r] = sum > 1e-6f ? w4[r] / sum : 0;
                    }
                }
            }
            if (pr->indices) for (cgltf_size i = 0; i + 2 < pr->indices->count; i += 3)
                meshes__tri(&b, first + (uint32_t)cgltf_accessor_read_index(pr->indices, i), first + (uint32_t)cgltf_accessor_read_index(pr->indices, i + 1),
                    first + (uint32_t)cgltf_accessor_read_index(pr->indices, i + 2));
            else for (uint32_t i = 0; i + 2 < (uint32_t)pa->count; i += 3) meshes__tri(&b, first + i, first + i + 1, first + i + 2);
        }
    }
    if (A) gltf_clips(A, d, skin, mnode, mtarget, mntg);
    free(mnode); free(mtarget); free(mntg);
    if (!b.m.ni) { cgltf_free(d); anim_free(A); mesh_data_free(&b.m); snprintf(err, errcap, "no triangles in it"); return false; }
    finish(&b, out);
    if (A && !A->njoints && !A->nmorphs) { anim_free(A); A = NULL; }
    out->anim = A;
    animlist(A, path, 30);
    if (pic && pics_differ) note_add(note, notecap, "its parts have different pictures: drawn without them (one a mesh)");
    else if (pic) gltf_image(pic, path, out, note, notecap);
    cgltf_free(d);
    return true;
}

// ---- FBX (editor/engine/3rd/ufbx: 0.23.1) ----------------------------------------------------------------------------
// every visible mesh, triangulated, a vertex a corner; positions in its node's place (meters, y up); materials' base
// colours times the vertex colours, their texture (embedded, or a file beside it: PNG). A skin: the clusters' bones
// and their ancestors are the joints, a cluster a bind (inverse bind: geometry_to_bone, from the node's place); its
// blend channels (their last keyframe's shape at full weight); each animation stack sampled at the file's rate.
#include "3rd/ufbx/ufbx.h"

static void ufbx_m16(const ufbx_matrix *u, float o[16]) {
    for (int c = 0; c < 4; c++) { o[c * 4] = (float)u->cols[c].x; o[c * 4 + 1] = (float)u->cols[c].y; o[c * 4 + 2] = (float)u->cols[c].z; o[c * 4 + 3] = c == 3 ? 1.f : 0.f; }
}
// a texture's picture (a PNG: embedded, as written, or its name beside the model) into out's; false: none
static bool fbx_picture(ufbx_texture *t, const char *dir, mesh_data *out) {
    if (!t) return false;
    SDL_Surface *s = NULL;
    if (t->content.data && t->content.size) s = image_surface_mem(t->content.data, t->content.size);
    const char *names[2] = { t->filename.data, t->relative_filename.data };
    for (int k = 0; k < 2 && !s; k++) {
        const char *nm = names[k];
        if (!nm || !nm[0]) continue;
        s = image_surface(nm);
        if (!s) {
            const char *base = nm;
            for (const char *q = nm; *q; q++) if (*q == '/' || *q == '\\') base = q + 1;
            char file[1400];
            snprintf(file, sizeof file, "%s%s", dir, base);
            s = image_surface(file);
        }
    }
    SDL_Surface *r = s ? SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32) : NULL;
    SDL_DestroySurface(s);
    if (!r) return false;
    out->tex = malloc((size_t)r->w * r->h * 4);
    for (int y = 0; y < r->h; y++) memcpy(out->tex + (size_t)y * r->w * 4, (uint8_t *)r->pixels + (size_t)y * r->pitch, (size_t)r->w * 4);
    out->tw = r->w; out->th = r->h;
    SDL_DestroySurface(r);
    return true;
}

bool mesh_fbx(const char *path, mesh_data *out, char *err, int errcap, char *note, int notecap) {
    memset(out, 0, sizeof *out);
    if (note && notecap) note[0] = 0;
    ufbx_load_opts opt = { 0 };
    opt.target_axes = ufbx_axes_right_handed_y_up;
    opt.target_unit_meters = 1.0f;
    opt.generate_missing_normals = true;
    ufbx_error uerr;
    ufbx_scene *sc = ufbx_load_file(path, &opt, &uerr);
    if (!sc) { snprintf(err, errcap, "FBX: %s", uerr.description.data); return false; }
    char dir[1024];
    SDL_strlcpy(dir, path, sizeof dir);
    char *sl = strrchr(dir, '/'), *bs = strrchr(dir, '\\');
    if (bs > sl) sl = bs;
    if (sl) sl[1] = 0; else dir[0] = 0;
    int nv = 0;
    for (size_t i = 0; i < sc->meshes.count; i++) {
        ufbx_mesh *me = sc->meshes.data[i];
        if (!me->instances.count || !me->instances.data[0]->visible) continue;   // (hidden: a rig's helper boxes, say)
        nv += (int)me->num_triangles * 3;
    }
    if (!nv) { ufbx_free_scene(sc); snprintf(err, errcap, "no triangles in it"); return false; }
    build b = { 0 };
    b.capv = nv; b.capi = nv;
    b.m.v = malloc(sizeof *b.m.v * (size_t)nv); b.m.i = malloc(sizeof *b.m.i * (size_t)nv);
    mesh_anim *A = anim_new();
    // the skeleton: every skinned mesh's clusters' bones, and their ancestors (the scene's root left out)
    int nnodes = (int)sc->nodes.count, nb = 0;
    int *jof = malloc(sizeof(int) * (size_t)(nnodes + 1));
    for (int i = 0; i < nnodes; i++) jof[i] = -1;
    for (size_t i = 0; i < sc->skin_clusters.count; i++) {
        ufbx_node *bn = sc->skin_clusters.data[i]->bone_node;
        for (; bn && !bn->is_root; bn = bn->parent) jof[bn->typed_id] = 0;
        nb++;
    }
    if (nb) {
        int nj = 0;
        for (int depth = 0; depth < 256; depth++) for (int i = 0; i < nnodes; i++)   // (parents first: by depth)
            if (jof[i] == 0 && (int)sc->nodes.data[i]->node_depth == depth) jof[i] = -2 - nj++;
        for (int i = 0; i < nnodes; i++) jof[i] = jof[i] <= -2 ? -2 - jof[i] : -1;
        A->joints = calloc((size_t)nj, sizeof *A->joints);
        A->bind_joint = calloc((size_t)nb, sizeof(int));
        A->ibm = calloc((size_t)nb * 16, sizeof(float));
        A->jnt = calloc((size_t)nv * 4, sizeof(uint16_t));
        A->wgt = calloc((size_t)nv * 4, sizeof(float));
        if (A->joints && A->bind_joint && A->ibm && A->jnt && A->wgt) { A->njoints = nj; A->nbinds = nb; }
        for (int i = 0; i < nnodes && A->njoints; i++) {
            if (jof[i] < 0) continue;
            ufbx_node *nd = sc->nodes.data[i];
            mesh_joint *J = &A->joints[jof[i]];
            J->parent = nd->parent && !nd->parent->is_root ? jof[nd->parent->typed_id] : -1;
            m4_ident(J->base);
            if (J->parent < 0 && nd->parent) ufbx_m16(&nd->parent->node_to_world, J->base);
            ufbx_transform lt = nd->local_transform;
            J->t[0] = (float)lt.translation.x; J->t[1] = (float)lt.translation.y; J->t[2] = (float)lt.translation.z;
            J->r[0] = (float)lt.rotation.x; J->r[1] = (float)lt.rotation.y; J->r[2] = (float)lt.rotation.z; J->r[3] = (float)lt.rotation.w;
            J->s[0] = (float)lt.scale.x; J->s[1] = (float)lt.scale.y; J->s[2] = (float)lt.scale.z;
            SDL_strlcpy(J->name, nd->name.data, sizeof J->name);
        }
    }
    int nmo = 0;                          // blend shapes: a channel each
    for (size_t i = 0; i < sc->meshes.count; i++) {
        ufbx_mesh *me = sc->meshes.data[i];
        if (!me->instances.count || !me->instances.data[0]->visible) continue;
        for (size_t d = 0; d < me->blend_deformers.count; d++) nmo += (int)me->blend_deformers.data[d]->channels.count;
    }
    if (nmo > 256) nmo = 256;
    ufbx_blend_channel **mch = nmo ? calloc((size_t)nmo, sizeof *mch) : NULL;
    if (nmo && mch) { A->morphs = calloc((size_t)nmo, sizeof *A->morphs); if (!A->morphs) nmo = 0; }
    ufbx_texture *pic = NULL;
    bool pics_differ = false;
    int v0 = 0;
    for (size_t i = 0; i < sc->meshes.count; i++) {
        ufbx_mesh *me = sc->meshes.data[i];
        if (!me->instances.count || !me->instances.data[0]->visible) continue;
        ufbx_node *nd = me->instances.data[0];   // (its first instance)
        int mo0 = A->nmorphs, mon = 0;
        for (size_t d = 0; A->morphs && d < me->blend_deformers.count; d++) {
            ufbx_blend_deformer *bd = me->blend_deformers.data[d];
            for (size_t c = 0; c < bd->channels.count && A->nmorphs < nmo; c++) {
                ufbx_blend_channel *ch = bd->channels.data[c];
                if (!ch->keyframes.count || !ch->keyframes.data[ch->keyframes.count - 1].shape) continue;
                mesh_morph *M = &A->morphs[A->nmorphs];
                SDL_strlcpy(M->name, ch->name.data, sizeof M->name);
                M->first = v0; M->count = (int)me->num_triangles * 3;
                M->dpos = calloc((size_t)M->count * 3, sizeof(float));
                if (ch->keyframes.data[ch->keyframes.count - 1].shape->normal_offsets.count) M->dnrm = calloc((size_t)M->count * 3, sizeof(float));
                if (!M->dpos) continue;
                mch[A->nmorphs++] = ch; mon++;
            }
        }
        ufbx_matrix GW = nd->geometry_to_world, GN = ufbx_matrix_for_normals(&GW), WG = ufbx_matrix_invert(&GW);
        ufbx_skin_deformer *sk = A->nbinds && me->skin_deformers.count ? me->skin_deformers.data[0] : NULL;
        if (sk) for (size_t c = 0; c < sk->clusters.count; c++) {   // (its binds: from the node's place to the bone)
            ufbx_skin_cluster *cl = sk->clusters.data[c];
            int bi = (int)cl->typed_id;
            if (bi < 0 || bi >= A->nbinds || !cl->bone_node) continue;
            ufbx_matrix ib = ufbx_matrix_mul(&cl->geometry_to_bone, &WG);
            ufbx_m16(&ib, &A->ibm[bi * 16]);
            A->bind_joint[bi] = jof[cl->bone_node->typed_id] >= 0 ? jof[cl->bone_node->typed_id] : 0;
        }
        uint32_t tri3[64 * 3];
        int nmat = me->materials.count ? (int)me->materials.count : 1;
        for (int mt = 0; mt < nmat; mt++) {   // (a material at a time: its faces)
            float base[4] = { 1, 1, 1, 1 };
            ufbx_material *ma = me->materials.count ? me->materials.data[mt] : NULL;
            if (ma) {
                ufbx_material_map *bc = &ma->pbr.base_color;
                if (bc->has_value) { base[0] = (float)bc->value_vec4.x; base[1] = (float)bc->value_vec4.y; base[2] = (float)bc->value_vec4.z; }
                if (ma->pbr.base_factor.has_value) for (int r = 0; r < 3; r++) base[r] *= (float)ma->pbr.base_factor.value_real;
                ufbx_texture *tx = bc->texture ? bc->texture : ma->fbx.diffuse_color.texture;
                if (tx) {
                    base[0] = base[1] = base[2] = 1;   // (a texture: as it is, not dimmed by FBX's 0.8 diffuse)
                    if (pic && pic != tx && strcmp(pic->filename.data, tx->filename.data)) pics_differ = true;
                    if (!pic) pic = tx;
                }
            }
            for (size_t f = 0; f < me->faces.count; f++) {
                if (me->materials.count && me->face_material.count && (int)me->face_material.data[f] != mt) continue;
                uint32_t n = ufbx_triangulate_face(tri3, sizeof tri3 / sizeof *tri3, me, me->faces.data[f]);
                for (uint32_t k = 0; k < n * 3 && v0 < nv; k++, v0++) {
                    uint32_t ix = tri3[k];
                    ufbx_vec3 wp = ufbx_transform_position(&GW, ufbx_get_vertex_vec3(&me->vertex_position, ix));
                    rd_vtx3 *V = &b.m.v[v0];
                    *V = (rd_vtx3){ { (float)wp.x, (float)wp.y, (float)wp.z }, { 0, 1, 0 }, { 0, 0 }, { 255, 255, 255, 255 } };
                    if (me->vertex_normal.exists) {
                        ufbx_vec3 nn = ufbx_transform_direction(&GN, ufbx_get_vertex_vec3(&me->vertex_normal, ix));
                        double l = sqrt(nn.x * nn.x + nn.y * nn.y + nn.z * nn.z);
                        if (l > 1e-12) { V->n[0] = (float)(nn.x / l); V->n[1] = (float)(nn.y / l); V->n[2] = (float)(nn.z / l); }
                    }
                    if (me->vertex_uv.exists) {
                        ufbx_vec2 uv = ufbx_get_vertex_vec2(&me->vertex_uv, ix);
                        V->uv[0] = (float)uv.x; V->uv[1] = 1 - (float)uv.y;   // (FBX's v goes up)
                    }
                    double cc[4] = { 1, 1, 1, 1 };
                    if (me->vertex_color.exists) { ufbx_vec4 c = ufbx_get_vertex_vec4(&me->vertex_color, ix); cc[0] = c.x; cc[1] = c.y; cc[2] = c.z; cc[3] = c.w; }
                    for (int r = 0; r < 4; r++) { double x = cc[r] * base[r]; V->rgba[r] = (uint8_t)(x <= 0 ? 0 : x >= 1 ? 255 : x * 255 + 0.5); }
                    b.m.i[v0] = (uint32_t)v0;
                    uint32_t vx = me->vertex_indices.data[ix];
                    for (int q = mo0; q < mo0 + mon; q++) {   // (its offsets in each blend shape, placed as the vertex is)
                        mesh_morph *M = &A->morphs[q];
                        ufbx_blend_shape *bsh = mch[q]->keyframes.data[mch[q]->keyframes.count - 1].shape;
                        int at = v0 - M->first;
                        if (at < 0 || at >= M->count) continue;
                        ufbx_vec3 dd = ufbx_transform_direction(&GW, ufbx_get_blend_shape_vertex_offset(bsh, vx));
                        M->dpos[at * 3] = (float)dd.x; M->dpos[at * 3 + 1] = (float)dd.y; M->dpos[at * 3 + 2] = (float)dd.z;
                        if (M->dnrm) {
                            uint32_t oi = ufbx_get_blend_shape_offset_index(bsh, vx);
                            if (oi != UFBX_NO_INDEX && oi < bsh->normal_offsets.count) {
                                ufbx_vec3 dn = ufbx_transform_direction(&GN, bsh->normal_offsets.data[oi]);
                                M->dnrm[at * 3] = (float)dn.x; M->dnrm[at * 3 + 1] = (float)dn.y; M->dnrm[at * 3 + 2] = (float)dn.z;
                            }
                        }
                    }
                    if (sk && vx < sk->vertices.count) {   // (its 4 heaviest weights, normalized)
                        ufbx_skin_vertex sv = sk->vertices.data[vx];
                        float sum = 0;
                        int cnt = sv.num_weights < 4 ? (int)sv.num_weights : 4;
                        for (int r = 0; r < cnt; r++) {
                            ufbx_skin_weight w = sk->weights.data[sv.weight_begin + r];
                            A->jnt[v0 * 4 + r] = (uint16_t)sk->clusters.data[w.cluster_index]->typed_id;
                            A->wgt[v0 * 4 + r] = (float)w.weight;
                            sum += (float)w.weight;
                        }
                        for (int r = 0; r < cnt; r++) A->wgt[v0 * 4 + r] = sum > 1e-6f ? A->wgt[v0 * 4 + r] / sum : 0;
                    }
                }
            }
        }
    }
    b.m.nv = b.m.ni = v0;
    for (int k = 0; k < A->nmorphs; k++) if (A->morphs[k].first + A->morphs[k].count > v0) A->morphs[k].count = v0 - A->morphs[k].first;
    // the clips: each animation stack, sampled a frame at a time, every joint and blend shape
    double fps = sc->settings.frames_per_second > 0 ? sc->settings.frames_per_second : 30;
    if ((A->njoints || A->nmorphs) && sc->anim_stacks.count) A->clips = calloc(sc->anim_stacks.count, sizeof *A->clips);
    for (size_t a = 0; A->clips && a < sc->anim_stacks.count; a++) {
        ufbx_anim_stack *st = sc->anim_stacks.data[a];
        mesh_clip *C = &A->clips[A->nclips];
        C->src = -1;
        SDL_strlcpy(C->name, st->name.length ? st->name.data : "clip", sizeof C->name);
        double dur = st->time_end - st->time_begin;
        int keys = (int)floor(dur * fps + 0.5) + 1;
        keys = keys < 1 ? 1 : keys > 100000 ? 100000 : keys;
        C->chan = calloc((size_t)A->njoints * 3 + (size_t)A->nmorphs + 1, sizeof *C->chan);
        if (!C->chan) continue;
        C->duration = (float)((keys - 1) / fps);
        for (int i = 0; i < nnodes; i++) {
            if (jof[i] < 0) continue;
            mesh_chan *K = &C->chan[C->nchan];
            bool ok = true;
            for (int pth = 0; pth < 3; pth++) {
                K[pth].joint = jof[i]; K[pth].path = pth; K[pth].n = keys;
                K[pth].times = malloc(sizeof(float) * (size_t)keys);
                K[pth].vals = malloc(sizeof(float) * (size_t)keys * (pth == 1 ? 4 : 3));
                ok = ok && K[pth].times && K[pth].vals;
            }
            if (!ok) { for (int pth = 0; pth < 3; pth++) { free(K[pth].times); free(K[pth].vals); K[pth].times = K[pth].vals = NULL; } continue; }
            for (int k = 0; k < keys; k++) {
                ufbx_transform tr = ufbx_evaluate_transform(st->anim, sc->nodes.data[i], st->time_begin + k / fps);
                for (int pth = 0; pth < 3; pth++) K[pth].times[k] = (float)(k / fps);
                K[0].vals[k * 3] = (float)tr.translation.x; K[0].vals[k * 3 + 1] = (float)tr.translation.y; K[0].vals[k * 3 + 2] = (float)tr.translation.z;
                K[1].vals[k * 4] = (float)tr.rotation.x; K[1].vals[k * 4 + 1] = (float)tr.rotation.y; K[1].vals[k * 4 + 2] = (float)tr.rotation.z; K[1].vals[k * 4 + 3] = (float)tr.rotation.w;
                K[2].vals[k * 3] = (float)tr.scale.x; K[2].vals[k * 3 + 1] = (float)tr.scale.y; K[2].vals[k * 3 + 2] = (float)tr.scale.z;
            }
            C->nchan += 3;
        }
        for (int k = 0; k < A->nmorphs; k++) {   // (each blend shape's weight, a frame at a time)
            mesh_chan *K = &C->chan[C->nchan];
            K->joint = k; K->path = 3; K->n = keys;
            K->times = malloc(sizeof(float) * (size_t)keys); K->vals = malloc(sizeof(float) * (size_t)keys);
            if (!K->times || !K->vals) { free(K->times); free(K->vals); K->times = K->vals = NULL; continue; }
            for (int f = 0; f < keys; f++) { K->times[f] = (float)(f / fps); K->vals[f] = (float)ufbx_evaluate_blend_weight(st->anim, mch[k], st->time_begin + f / fps); }
            C->nchan++;
        }
        A->nclips++;
    }
    free(mch); free(jof);
    finish(&b, out);
    if (!A->njoints && !A->nmorphs) { anim_free(A); A = NULL; }
    out->anim = A;
    animlist(A, path, (float)fps);
    if (pic && pics_differ) note_add(note, notecap, "its parts have different pictures: drawn with the first");
    if (pic && !fbx_picture(pic, dir, out)) note_add(note, notecap, "its picture isn't one it can read: drawn without it");
    ufbx_free_scene(sc);
    return true;
}

// sub-clips: "<file>@animlist.txt", then "animlist.txt" beside it; a line "frame: 66-85 Run (Loop)": frames of the
// first clip (fps: the file's), a clip of its own (the whole take again, or a name there already, left out)
static void animlist(mesh_anim *A, const char *file, float fps) {
    if (!A || !A->nclips) return;
    char dir[1024], lists[2][1100];
    SDL_strlcpy(dir, file, sizeof dir);
    char *sl = strrchr(dir, '/'), *bs = strrchr(dir, '\\');
    if (bs > sl) sl = bs;
    if (sl) sl[1] = 0; else dir[0] = 0;
    snprintf(lists[0], sizeof lists[0], "%s@animlist.txt", file);
    snprintf(lists[1], sizeof lists[1], "%sanimlist.txt", dir);
    for (int f = 0; f < 2; f++) {
        char *txt = SDL_LoadFile(lists[f], NULL);
        if (!txt) continue;
        for (char *line = txt; line && *line; ) {
            char *next = strchr(line, '\n');
            if (next) *next++ = 0;
            int a = 0, e = 0, used = 0;
            char *fr = strstr(line, "frame:");
            if (fr && sscanf(fr + 6, " %d - %d %n", &a, &e, &used) >= 2 && used > 0 && e >= a) {
                char name[64];
                SDL_strlcpy(name, fr + 6 + used, sizeof name);
                size_t n = strlen(name);
                while (n && (name[n - 1] == '\r' || name[n - 1] == ' ' || name[n - 1] == '\t')) name[--n] = 0;
                bool loops = false;
                if (n > 7 && !SDL_strcasecmp(name + n - 6, "(loop)")) { loops = true; name[n - 6] = 0; n -= 6; while (n && name[n - 1] == ' ') name[--n] = 0; }
                bool dup = !name[0];
                for (int c = 0; c < A->nclips && !dup; c++) if (!strcmp(A->clips[c].name, name)) dup = true;
                if (!dup && a == 0 && e / fps >= A->clips[0].duration - 1e-3f && A->clips[0].src < 0) dup = true;   // (the whole take again)
                mesh_clip *cl = dup ? NULL : realloc(A->clips, sizeof *cl * (size_t)(A->nclips + 1));
                if (cl) {
                    A->clips = cl;
                    mesh_clip *C = &A->clips[A->nclips++];
                    memset(C, 0, sizeof *C);
                    SDL_strlcpy(C->name, name, sizeof C->name);
                    C->src = 0; C->start = a / fps; C->duration = (e - a) / fps; C->loops = loops;
                }
            }
            line = next;
        }
        SDL_free(txt);
    }
}

// ---- posing (Replay's mesh3d_pose, mesh3d_skin, mesh3d_morph) ------------------------------------------------
static void q_slerp(const float a[4], const float b0[4], float t, float o[4]) {
    float b[4] = { b0[0], b0[1], b0[2], b0[3] }, d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    if (d < 0) { d = -d; for (int k = 0; k < 4; k++) b[k] = -b[k]; }   // (the short way round)
    float ka = 1 - t, kb = t;
    if (d < 0.9995f) { float th = acosf(d), s = sinf(th); ka = sinf((1 - t) * th) / s; kb = sinf(t * th) / s; }
    float l = 0;
    for (int k = 0; k < 4; k++) { o[k] = a[k] * ka + b[k] * kb; l += o[k] * o[k]; }
    l = l > 1e-12f ? 1 / sqrtf(l) : 1;
    for (int k = 0; k < 4; k++) o[k] *= l;
}
static void m4_trs_q(const float t[3], const float q[4], const float s[3], float o[16]) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float R[9] = { 1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w),     // (columns)
                   2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w),
                   2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y) };
    float m[16] = { R[0] * s[0], R[1] * s[0], R[2] * s[0], 0, R[3] * s[1], R[4] * s[1], R[5] * s[1], 0,
                    R[6] * s[2], R[7] * s[2], R[8] * s[2], 0, t[0], t[1], t[2], 1 };
    memcpy(o, m, sizeof m);
}
static void m4_mul16(const float a[16], const float b[16], float o[16]) {   // (column-major a * b)
    float r[16];
    for (int c = 0; c < 4; c++) for (int k = 0; k < 4; k++)
        r[c * 4 + k] = a[k] * b[c * 4] + a[4 + k] * b[c * 4 + 1] + a[8 + k] * b[c * 4 + 2] + a[12 + k] * b[c * 4 + 3];
    memcpy(o, r, sizeof r);
}
static void chan_sample(const mesh_chan *K, float t, float *out) {
    int comp = K->path == 1 ? 4 : K->path == 3 ? 1 : 3;
    if (!K->n || !K->times) return;
    if (t <= K->times[0] || K->n == 1) { memcpy(out, K->vals, sizeof(float) * comp); return; }
    if (t >= K->times[K->n - 1]) { memcpy(out, &K->vals[(K->n - 1) * comp], sizeof(float) * comp); return; }
    int lo = 0, hi = K->n - 1;            // (the key before t: a binary search)
    while (hi - lo > 1) { int mid = (lo + hi) / 2; if (K->times[mid] <= t) lo = mid; else hi = mid; }
    const float *a = &K->vals[lo * comp], *b = &K->vals[hi * comp];
    float span = K->times[hi] - K->times[lo], u = span > 1e-9f ? (t - K->times[lo]) / span : 0;
    if (K->step) u = 0;
    if (comp == 4) q_slerp(a, b, u, out);
    else for (int c = 0; c < comp; c++) out[c] = a[c] + (b[c] - a[c]) * u;
}
static const mesh_clip *clip_at(const mesh_anim *A, int clip, float *t, bool loop) {   // (a sub-clip: its source, its time there)
    if (clip < 0 || clip >= A->nclips) return NULL;
    const mesh_clip *C = &A->clips[clip];
    if (loop && C->duration > 0) { *t = fmodf(*t, C->duration); if (*t < 0) *t += C->duration; }
    if (C->src >= 0 && C->src < A->nclips) { *t = C->start + (*t < 0 ? 0 : *t > C->duration ? C->duration : *t); C = &A->clips[C->src]; }
    return C;
}
static void pose_sample(const mesh_anim *A, int clip, float t, bool loop, float *T, uint8_t *moved) {   // T: 10 floats a joint
    for (int j = 0; j < A->njoints; j++) { memcpy(&T[j * 10], A->joints[j].t, 12); memcpy(&T[j * 10 + 3], A->joints[j].r, 16); memcpy(&T[j * 10 + 7], A->joints[j].s, 12); }
    const mesh_clip *C = clip_at(A, clip, &t, loop);
    for (int k = 0; C && k < C->nchan; k++) {
        const mesh_chan *K = &C->chan[k];
        if (K->path == 3 || K->joint < 0 || K->joint >= A->njoints) continue;
        chan_sample(K, t, &T[K->joint * 10 + (K->path == 0 ? 0 : K->path == 1 ? 3 : 7)]);
        moved[K->joint] = 1;
    }
}
static void weights_sample(const mesh_anim *A, int clip, float t, bool loop, float *w) {
    for (int k = 0; k < A->nmorphs; k++) w[k] = A->morphs[k].def;
    const mesh_clip *C = clip_at(A, clip, &t, loop);
    for (int k = 0; C && k < C->nchan; k++) if (C->chan[k].path == 3 && C->chan[k].joint >= 0 && C->chan[k].joint < A->nmorphs) chan_sample(&C->chan[k], t, &w[C->chan[k].joint]);
}

int mesh_clip_index(const mesh_data *m, const char *name) {
    const mesh_anim *A = m ? m->anim : NULL;
    if (!A || !name || !*name) return -1;
    for (int c = 0; c < A->nclips; c++) if (!strcmp(A->clips[c].name, name)) return c;
    char *end;
    long k = strtol(name, &end, 10);
    return !*end && k >= 1 && k <= A->nclips ? (int)k - 1 : -1;
}
int mesh_morph_index(const mesh_data *m, const char *name) {
    const mesh_anim *A = m ? m->anim : NULL;
    for (int k = 0; A && name && k < A->nmorphs; k++) {
        const char *n = A->morphs[k].name, *u = strrchr(n, '_');
        if (!strcmp(n, name) || (u && !strcmp(u + 1, name))) return k;
    }
    return -1;
}

// the joints' matrices in the model's space for a pose (G: 16 floats a joint)
static bool pose_joints(const mesh_anim *A, const mesh_pose_in *in, float w2, float *G) {
    int n = A->njoints;
    float *T = malloc(sizeof(float) * 10 * n);
    uint8_t *done = calloc((size_t)n, 1), *moved = calloc((size_t)n, 1);
    if (!T || !done || !moved) { free(T); free(done); free(moved); return false; }
    pose_sample(A, in->clip, in->t, in->loop, T, moved);
    if (w2 > 0) {                         // (a second clip: translation and scale mixed, rotation slerped)
        float *T2 = malloc(sizeof(float) * 10 * n);
        if (T2) {
            pose_sample(A, in->clip2, in->t2, in->loop2, T2, moved);
            for (int j = 0; j < n; j++) {
                float *a = &T[j * 10], *b = &T2[j * 10], q[4];
                for (int k = 0; k < 3; k++) { a[k] += (b[k] - a[k]) * w2; a[7 + k] += (b[7 + k] - a[7 + k]) * w2; }
                q_slerp(&a[3], &b[3], w2, q);
                memcpy(&a[3], q, 16);
            }
            free(T2);
        }
    }
    for (int pass = 0; pass < n; pass++) {   // (parents first, in whatever order they come)
        bool any = false;
        for (int j = 0; j < n; j++) {
            if (done[j]) continue;
            int p = A->joints[j].parent;
            if (p >= 0 && !done[p]) { any = true; continue; }
            float L[16];
            if (A->joints[j].has_matrix && !moved[j]) memcpy(L, A->joints[j].matrix, sizeof L);
            else m4_trs_q(&T[j * 10], &T[j * 10 + 3], &T[j * 10 + 7], L);
            m4_mul16(p >= 0 ? &G[p * 16] : A->joints[j].base, L, &G[j * 16]);
            done[j] = 1;
        }
        if (!any) break;
    }
    free(T); free(done); free(moved);
    return true;
}
bool mesh_joints(const mesh_data *m, const mesh_pose_in *in, float *joints) {
    const mesh_anim *A = m ? m->anim : NULL;
    if (!A || !A->njoints || !in) return false;
    float w2 = in->w2 < 0 ? 0 : in->w2 > 1 ? 1 : in->w2;
    return pose_joints(A, in, w2, joints);
}

bool mesh_pose(const mesh_data *m, const mesh_pose_in *in, rd_vtx3 *out, float *joints) {
    memcpy(out, m->v, sizeof *out * (size_t)m->nv);
    const mesh_anim *A = m->anim;
    if (!A || !in) return false;
    float w2 = in->w2 < 0 ? 0 : in->w2 > 1 ? 1 : in->w2;
    if (A->nmorphs) {                     // blend shapes: their defaults, the clip's (the second mixed in), the ones set
        float w[256], wb[256];
        weights_sample(A, in->clip, in->t, in->loop, w);
        if (w2 > 0) { weights_sample(A, in->clip2, in->t2, in->loop2, wb); for (int k = 0; k < A->nmorphs; k++) w[k] += (wb[k] - w[k]) * w2; }
        if (in->morphs) for (int k = 0; k < A->nmorphs; k++) if (in->morphs[k] == in->morphs[k]) w[k] = in->morphs[k];
        for (int k = 0; k < A->nmorphs; k++) {
            const mesh_morph *M = &A->morphs[k];
            if (w[k] == 0 || M->first < 0 || M->first + M->count > m->nv) continue;
            for (int i = 0; i < M->count; i++) {
                rd_vtx3 *V = &out[M->first + i];
                for (int r = 0; r < 3; r++) V->p[r] += M->dpos[i * 3 + r] * w[k];
                if (M->dnrm) for (int r = 0; r < 3; r++) V->n[r] += M->dnrm[i * 3 + r] * w[k];
            }
        }
    }
    if (!A->njoints || !A->jnt) {         // (no skin: the normals whole again)
        for (int i = 0; A->nmorphs && i < m->nv; i++) {
            float *n = out[i].n, l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (l > 1e-12f) for (int r = 0; r < 3; r++) n[r] /= l;
        }
        return true;
    }
    int n = A->njoints;
    float *G = malloc(sizeof(float) * 16 * n), *mats = malloc(sizeof(float) * 16 * (size_t)A->nbinds);
    if (!G || !mats || !pose_joints(A, in, w2, G)) { free(G); free(mats); return true; }
    if (joints) memcpy(joints, G, sizeof(float) * 16 * (size_t)n);
    for (int bi = 0; bi < A->nbinds; bi++) {
        int j = A->bind_joint[bi] < 0 ? 0 : A->bind_joint[bi] >= n ? n - 1 : A->bind_joint[bi];
        m4_mul16(&G[j * 16], &A->ibm[bi * 16], &mats[bi * 16]);
    }
    for (int i = 0; i < m->nv; i++) {     // each vertex by its 4 weighted matrices, its normal too
        rd_vtx3 *V = &out[i];
        const float *w = &A->wgt[i * 4];
        const uint16_t *jj = &A->jnt[i * 4];
        float P[3] = { V->p[0], V->p[1], V->p[2] }, N[3] = { V->n[0], V->n[1], V->n[2] }, M[12] = { 0 }, sum = w[0] + w[1] + w[2] + w[3];
        if (sum >= 1e-6f) {
            for (int k = 0; k < 4; k++) {
                if (w[k] == 0 || jj[k] >= A->nbinds) continue;
                const float *X = &mats[jj[k] * 16];
                for (int c = 0; c < 3; c++) for (int r = 0; r < 3; r++) M[c * 3 + r] += X[c * 4 + r] * w[k];
                for (int r = 0; r < 3; r++) M[9 + r] += X[12 + r] * w[k];
            }
            for (int r = 0; r < 3; r++) V->p[r] = M[r] * P[0] + M[3 + r] * P[1] + M[6 + r] * P[2] + M[9 + r];
            for (int r = 0; r < 3; r++) V->n[r] = M[r] * N[0] + M[3 + r] * N[1] + M[6 + r] * N[2];
        }
        float l = sqrtf(V->n[0] * V->n[0] + V->n[1] * V->n[1] + V->n[2] * V->n[2]);
        if (l > 1e-12f) for (int r = 0; r < 3; r++) V->n[r] /= l;
    }
    free(G); free(mats);
    return true;
}

// ---- posed on the GPU (rd.h: rd_vtx_skin, rd_item3.pose) ----------------------------------------------------------------
int mesh_pose_vec4s(const mesh_data *m) { return m->anim ? (m->anim->njoints && m->anim->jnt ? m->anim->nbinds * 3 : 0) + (m->anim->nmorphs + 3) / 4 : 0; }
static void morph_weights(const mesh_anim *A, const mesh_pose_in *in, float w2, float w[256]) {
    float wb[256];
    weights_sample(A, in->clip, in->t, in->loop, w);
    if (w2 > 0) { weights_sample(A, in->clip2, in->t2, in->loop2, wb); for (int k = 0; k < A->nmorphs; k++) w[k] += (wb[k] - w[k]) * w2; }
    if (in->morphs) for (int k = 0; k < A->nmorphs; k++) if (in->morphs[k] == in->morphs[k]) w[k] = in->morphs[k];
}
bool mesh_pose_gpu(const mesh_data *m, const mesh_pose_in *in, float *pose) {
    const mesh_anim *A = m->anim;
    if (!A || !in || A->nmorphs > 255) return false;
    float w2 = in->w2 < 0 ? 0 : in->w2 > 1 ? 1 : in->w2;
    int nb = 0;
    if (A->njoints && A->jnt) {
        float *G = malloc(sizeof(float) * 16 * (size_t)A->njoints);
        if (!G || !pose_joints(A, in, w2, G)) { free(G); return false; }
        nb = A->nbinds;
        for (int b = 0; b < nb; b++) {
            int j = A->bind_joint[b] < 0 ? 0 : A->bind_joint[b] >= A->njoints ? A->njoints - 1 : A->bind_joint[b];
            float M[16];
            m4_mul16(&G[j * 16], &A->ibm[b * 16], M);
            for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++) pose[(b * 3 + r) * 4 + c] = M[c * 4 + r];
        }
        free(G);
    }
    if (A->nmorphs) {
        float w[256] = { 0 };
        morph_weights(A, in, w2, w);
        memset(pose + nb * 12, 0, sizeof(float) * 4 * (size_t)((A->nmorphs + 3) / 4));
        memcpy(pose + nb * 12, w, sizeof(float) * (size_t)A->nmorphs);
    }
    return true;
}
void mesh_boxes_make(const mesh_data *m, mesh_boxes *o) {
    const mesh_anim *A = m->anim;
    memset(o, 0, sizeof *o);
    o->n = A && A->njoints && A->jnt ? A->nbinds : 0;
    o->b = malloc(sizeof *o->b * (size_t)(o->n + 1));
    for (int i = 0; i <= o->n; i++) for (int k = 0; k < 3; k++) { float *b = i < o->n ? o->b[i] : o->still; b[k] = 1e30f; b[3 + k] = -1e30f; }
    for (int i = 0; i < m->nv; i++) {
        bool held = false;
        for (int k = 0; k < 4 && o->n; k++) {
            int j = A->jnt[i * 4 + k];
            if (A->wgt[i * 4 + k] <= 0 || j >= o->n) continue;
            held = true;
            for (int r = 0; r < 3; r++) { float x = m->v[i].p[r]; if (x < o->b[j][r]) o->b[j][r] = x; if (x > o->b[j][3 + r]) o->b[j][3 + r] = x; }
        }
        if (held) continue;
        o->any_still = true;
        for (int r = 0; r < 3; r++) { float x = m->v[i].p[r]; if (x < o->still[r]) o->still[r] = x; if (x > o->still[3 + r]) o->still[3 + r] = x; }
    }
    for (int k = 0; A && k < A->nmorphs; k++) {   // (all of them at once, each whole: the farthest a vertex goes)
        float most = 0;
        for (int i = 0; i < A->morphs[k].count; i++) { const float *d = &A->morphs[k].dpos[i * 3]; float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]); if (l > most) most = l; }
        o->reach += most;
    }
}
void mesh_boxes_free(mesh_boxes *o) { free(o->b); memset(o, 0, sizeof *o); }
void mesh_pose_bounds(const mesh_data *m, const mesh_boxes *o, const float *pose, float lo[3], float hi[3]) {
    (void)m;
    for (int k = 0; k < 3; k++) { lo[k] = 1e30f; hi[k] = -1e30f; }
    for (int i = 0; i <= o->n; i++) {     // (a vertex is between where its joints would each put it: inside the box round all their boxes)
        const float *b = i < o->n ? o->b[i] : o->still;
        if (b[0] > b[3]) continue;
        for (int r = 0; r < 3; r++) {
            float c = 0, e = 0;
            if (i < o->n) { const float *M = &pose[(i * 3 + r) * 4]; c = M[3]; for (int k = 0; k < 3; k++) { c += M[k] * (b[k] + b[3 + k]) * 0.5f; e += fabsf(M[k]) * ((b[3 + k] - b[k]) * 0.5f + o->reach); } }
            else { c = (b[r] + b[3 + r]) * 0.5f; e = (b[3 + r] - b[r]) * 0.5f + o->reach; }
            if (c - e < lo[r]) lo[r] = c - e;
            if (c + e > hi[r]) hi[r] = c + e;
        }
    }
}
void mesh_cluster(const rd_vtx3 *v, int nv, const uint32_t *ix, int ni, int level, mesh_clusters *L) {
    float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
    for (int i = 0; i < nv; i++) for (int k = 0; k < 3; k++) { lo[k] = fminf(lo[k], v[i].p[k]); hi[k] = fmaxf(hi[k], v[i].p[k]); }
    float side = fmaxf(hi[0] - lo[0], fmaxf(hi[1] - lo[1], hi[2] - lo[2]));
    static const int cells[5] = { 0, 48, 24, 12, 6 };
    float cs = side / (float)cells[level < 1 ? 1 : level > 4 ? 4 : level];
    if (cs <= 0) cs = 1;
    int cap = 1;
    while (cap < nv * 2) cap <<= 1;
    uint64_t *keys = malloc(sizeof *keys * (size_t)cap);
    int *ids = malloc(sizeof *ids * (size_t)cap);
    for (int i = 0; i < cap; i++) keys[i] = ~0ull;
    L->map = realloc(L->map, sizeof(int) * (size_t)nv);
    L->nc = 0;
    for (int i = 0; i < nv; i++) {
        uint64_t gx = (uint64_t)((v[i].p[0] - lo[0]) / cs), gy = (uint64_t)((v[i].p[1] - lo[1]) / cs), gz = (uint64_t)((v[i].p[2] - lo[2]) / cs);
        uint64_t gu = (uint64_t)(int)floorf(v[i].uv[0] * 16) & 0xFF, gv = (uint64_t)(int)floorf(v[i].uv[1] * 16) & 0xFF;
        uint64_t key = (gx & 0xFFF) | (gy & 0xFFF) << 12 | (gz & 0xFFF) << 24 | gu << 36 | gv << 44;
        uint64_t h = (key * 0x9E3779B97F4A7C15ull) >> 20;
        int at = (int)(h & (uint64_t)(cap - 1));
        while (keys[at] != ~0ull && keys[at] != key) at = (at + 1) & (cap - 1);
        if (keys[at] == ~0ull) { keys[at] = key; ids[at] = L->nc++; }
        L->map[i] = ids[at];
    }
    free(keys); free(ids);
    L->idx = realloc(L->idx, sizeof(uint32_t) * (size_t)(ni > 0 ? ni : 1));
    L->ni = 0;
    for (int t = 0; t + 2 < ni; t += 3) {   // (collapsed triangles dropped)
        uint32_t a = (uint32_t)L->map[ix[t]], b = (uint32_t)L->map[ix[t + 1]], c = (uint32_t)L->map[ix[t + 2]];
        if (a == b || b == c || a == c) continue;
        L->idx[L->ni++] = a; L->idx[L->ni++] = b; L->idx[L->ni++] = c;
    }
}
void mesh_gpu_free(mesh_gpu *g) { free(g->v); free(g->i); free(g->skin); free(g->moves); memset(g, 0, sizeof *g); }
bool mesh_for_gpu(const mesh_data *m, int level, mesh_gpu *g) {
    const mesh_anim *A = m->anim;
    memset(g, 0, sizeof *g);
    if (!A || A->nmorphs > 255 || A->nbinds > 30000 || (!A->nmorphs && !(A->njoints && A->jnt))) return false;
    bool skin = A->njoints && A->jnt;
    mesh_clusters C = { 0 };
    int nc = m->nv;
    if (level > 0) {
        if (m->nv < 64) return false;
        mesh_cluster(m->v, m->nv, m->i, m->ni, level, &C);
        if (C.ni < 3 || C.nc >= m->nv) { free(C.map); free(C.idx); return false; }   // (no simpler)
        nc = C.nc;
    }
    g->nv = nc; g->ni = level > 0 ? C.ni : m->ni;
    g->v = calloc((size_t)nc, sizeof *g->v); g->skin = calloc((size_t)nc, sizeof *g->skin);
    g->i = malloc(sizeof *g->i * (size_t)g->ni);
    memcpy(g->i, level > 0 ? C.idx : m->i, sizeof *g->i * (size_t)g->ni);
    // which vertices a shape moves: each has its own moves, a pair of vec4s a shape
    uint8_t *moved = calloc((size_t)nc, 1);
    for (int k = 0; k < A->nmorphs; k++) {
        const mesh_morph *M = &A->morphs[k];
        if (M->first < 0 || M->first + M->count > m->nv) continue;
        for (int i = 0; i < M->count; i++) if (M->dpos[i * 3] != 0 || M->dpos[i * 3 + 1] != 0 || M->dpos[i * 3 + 2] != 0) moved[C.map ? C.map[M->first + i] : M->first + i] = 1;
    }
    for (int i = 0; i < nc; i++) { g->skin[i].morph = moved[i] ? (uint32_t)g->nmoves : RD_NO_MORPH; if (moved[i]) g->nmoves += A->nmorphs * 2; }
    if (g->nmoves) g->moves = calloc((size_t)g->nmoves * 4, sizeof(float));
    int *cn = calloc((size_t)nc, sizeof *cn);
    enum { MOST = 16 };                   // (a cluster's joints, before its 4 strongest are taken)
    struct mg__w { int n; uint16_t j[MOST]; float w[MOST]; } *wj = calloc((size_t)nc, sizeof *wj);
    for (int i = 0; i < m->nv; i++) {
        int c = C.map ? C.map[i] : i;
        if (!cn[c]++) g->v[c] = m->v[i];
        else for (int k = 0; k < 3; k++) { g->v[c].p[k] += m->v[i].p[k]; g->v[c].n[k] += m->v[i].n[k]; }
        for (int k = 0; k < 4 && skin; k++) {
            float w = A->wgt[i * 4 + k];
            uint16_t j = A->jnt[i * 4 + k];
            if (w <= 0 || j >= A->nbinds) continue;
            int at = 0;
            while (at < wj[c].n && wj[c].j[at] != j) at++;
            if (at == wj[c].n) { if (at == MOST) continue; wj[c].j[at] = j; wj[c].n++; }
            wj[c].w[at] += w;
        }
    }
    for (int k = 0; k < A->nmorphs && g->moves; k++) {
        const mesh_morph *M = &A->morphs[k];
        if (M->first < 0 || M->first + M->count > m->nv) continue;
        for (int i = 0; i < M->count; i++) {
            int c = C.map ? C.map[M->first + i] : M->first + i;
            if (!moved[c]) continue;
            float *d = &g->moves[((size_t)g->skin[c].morph + (size_t)k * 2) * 4];
            for (int r = 0; r < 3; r++) { d[r] += M->dpos[i * 3 + r] / (float)cn[c]; if (M->dnrm) d[4 + r] += M->dnrm[i * 3 + r] / (float)cn[c]; }
        }
    }
    for (int c = 0; c < nc; c++) {
        float k = cn[c] ? 1.0f / (float)cn[c] : 1;
        if (C.map) {
            for (int r = 0; r < 3; r++) g->v[c].p[r] *= k;
            float l = sqrtf(g->v[c].n[0] * g->v[c].n[0] + g->v[c].n[1] * g->v[c].n[1] + g->v[c].n[2] * g->v[c].n[2]);
            if (l > 0) for (int r = 0; r < 3; r++) g->v[c].n[r] /= l;
        }
        struct mg__w *W = &wj[c];
        float all = 0, kept = 0;
        for (int i = 0; i < W->n; i++) all += W->w[i];
        int pick[4], np = 0;
        for (; np < 4; np++) {
            int best = -1;
            for (int i = 0; i < W->n; i++) if (W->w[i] > 0 && (best < 0 || W->w[i] > W->w[best])) best = i;
            if (best < 0) break;
            pick[np] = W->j[best]; g->skin[c].j[np] = (uint16_t)pick[np];
            kept += W->w[best];
            float w = W->w[best] * k;
            W->w[best] = -w;
        }
        for (int i = 0; i < np; i++) for (int q = 0; q < W->n; q++) if (W->j[q] == pick[i] && W->w[q] < 0) {
            float w = -W->w[q] * (kept > 0 ? all / kept : 1);
            g->skin[c].w[i] = (uint16_t)(w >= 1 ? 65535 : w * 65535 + 0.5f);
        }
    }
    free(moved); free(cn); free(wj); free(C.map); free(C.idx);
    return true;
}

// a landscape (.landscape: editor/engine/landscape.h) as a mesh: its grid, a vertex a point (its colour, its normal)
static bool mesh__bounds(mesh_data *out) {
    for (int k = 0; k < 3; k++) { out->lo[k] = 1e30f; out->hi[k] = -1e30f; }
    for (int i = 0; i < out->nv; i++) for (int k = 0; k < 3; k++) {
        if (out->v[i].p[k] < out->lo[k]) out->lo[k] = out->v[i].p[k];
        if (out->v[i].p[k] > out->hi[k]) out->hi[k] = out->v[i].p[k];
    }
    return out->nv > 0;
}
static bool mesh__land_of(const char *path, land_settings *s, land *L, char *err, int errcap) {
    char *text = SDL_LoadFile(path, NULL);
    if (!text) { snprintf(err, errcap, "%s", SDL_GetError()); return false; }
    bool ok = land_parse(s, L, text, err, errcap);
    SDL_free(text);
    return ok;
}
static bool mesh_land(const char *path, mesh_data *out, char *err, int errcap) {
    memset(out, 0, sizeof *out);
    land_settings s;
    land *L = land_new();
    if (!L || !mesh__land_of(path, &s, L, err, errcap)) { land_free(L); return false; }
    int nx, nz;
    land_info(L, &nx, &nz, NULL, NULL);
    out->nv = nx * nz;
    out->ni = (nx - 1) * (nz - 1) * 6;
    out->v = calloc((size_t)out->nv, sizeof *out->v);
    out->i = malloc(sizeof *out->i * (size_t)out->ni);
    if (!out->v || !out->i) { land_free(L); mesh_data_free(out); snprintf(err, errcap, "out of memory"); return false; }
    double w, d;
    land_size(L, &w, &d);
    for (int j = 0; j < nz; j++) for (int i = 0; i < nx; i++) {
        rd_vtx3 *v = &out->v[j * nx + i];
        unsigned char c[3];
        land_point(L, i, j, v->p, v->n, c);
        v->uv[0] = (float)i / (nx - 1); v->uv[1] = (float)j / (nz - 1);
        v->rgba[0] = c[0]; v->rgba[1] = c[1]; v->rgba[2] = c[2]; v->rgba[3] = 255;
    }
    int k = 0;
    for (int j = 0; j + 1 < nz; j++) for (int i = 0; i + 1 < nx; i++) {
        uint32_t a = (uint32_t)(j * nx + i), b = a + 1, c = a + (uint32_t)nx, e = c + 1;
        out->i[k++] = a; out->i[k++] = c; out->i[k++] = b;
        out->i[k++] = b; out->i[k++] = c; out->i[k++] = e;
    }
    land_free(L);
    return mesh__bounds(out);
}
// foliage (.foliage: editor/engine/foliage.h) as one mesh: every copy's triangles, flat shaded; on its ground (a .landscape
// beside it, or in the world's assets/) when it names one. Each vertex's uv: how far it sways, its layer's fading (the
// renderer's, for a foliage item: rd_item3.foliage)
static bool mesh_foliage(const char *path, mesh_data *out, char *err, int errcap) {
    memset(out, 0, sizeof *out);
    char *text = SDL_LoadFile(path, NULL);
    if (!text) { snprintf(err, errcap, "%s", SDL_GetError()); return false; }
    fol_settings *s = fol_new();
    bool ok = s && fol_parse(s, text, err, errcap);
    SDL_free(text);
    if (!ok) { fol_free(s); return false; }
    land *G = NULL;
    if (s->ground[0]) {                   // (its ground: beside it, else the world's assets/)
        char dir[1400], name[300], p[1800];
        snprintf(dir, sizeof dir, "%s", path);
        char *sl = strrchr(dir, '/'), *bs = strrchr(dir, '\\');
        if (bs > sl) sl = bs;
        if (sl) sl[1] = 0; else dir[0] = 0;
        const char *g = s->ground;
        if (!strncmp(g, "/assets/", 8)) g += 8;
        while (*g == '/') g++;
        snprintf(name, sizeof name, "%s%s", g, strchr(g, '.') ? "" : ".landscape");
        land_settings ls;
        char e2[160];
        G = land_new();
        snprintf(p, sizeof p, "%s%s", dir, name);
        if (!mesh__land_of(p, &ls, G, e2, sizeof e2)) {
            snprintf(p, sizeof p, "%s../assets/%s", dir, name);
            if (!mesh__land_of(p, &ls, G, e2, sizeof e2)) { land_free(G); G = NULL; }
        }
    }
    fol_items *it = fol_items_new();
    fol_generate(s, G, it);
    int nt = fol_triangles(s, it, NULL, NULL, NULL, 0);
    float *pos = malloc(sizeof(float) * 9 * (size_t)(nt ? nt : 1)), *aux = malloc(sizeof(float) * 6 * (size_t)(nt ? nt : 1));
    unsigned char *rgb = malloc(3 * (size_t)(nt ? nt : 1));
    if (!pos || !rgb || !aux) nt = 0;
    else nt = fol_triangles(s, it, pos, rgb, aux, nt);
    fol_items_free(it); fol_free(s); land_free(G);
    if (nt <= 0) { free(pos); free(rgb); free(aux); snprintf(err, errcap, "nothing scattered"); return false; }
    out->nv = nt * 3; out->ni = nt * 3;
    out->v = calloc((size_t)out->nv, sizeof *out->v);
    out->i = malloc(sizeof *out->i * (size_t)out->ni);
    if (!out->v || !out->i) { free(pos); free(rgb); free(aux); mesh_data_free(out); snprintf(err, errcap, "out of memory"); return false; }
    for (int t = 0; t < nt; t++) {
        const float *a = pos + t * 9, *b = a + 3, *c = a + 6;
        float e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
        float n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
        float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (l < 1e-12f) { n[0] = 0; n[1] = 1; n[2] = 0; l = 1; }
        if (n[1] < 0) l = -l;             // (facing up: blades and leaves lit from either side)
        for (int k = 0; k < 3; k++) {
            rd_vtx3 *v = &out->v[t * 3 + k];
            memcpy(v->p, a + k * 3, sizeof v->p);
            v->n[0] = n[0] / l; v->n[1] = n[1] / l; v->n[2] = n[2] / l;
            v->rgba[0] = rgb[t * 3]; v->rgba[1] = rgb[t * 3 + 1]; v->rgba[2] = rgb[t * 3 + 2]; v->rgba[3] = 255;
            v->uv[0] = aux[(t * 3 + k) * 2]; v->uv[1] = aux[(t * 3 + k) * 2 + 1];   // (its uv: the renderer's sway and fade for foliage)
            out->i[t * 3 + k] = (uint32_t)(t * 3 + k);
        }
    }
    free(pos); free(rgb); free(aux);
    return mesh__bounds(out);
}

bool mesh_file(const char *path, mesh_data *out, char *err, int errcap, char *note, int notecap) {
    if (note && notecap) note[0] = 0;
    size_t l = strlen(path);
    bool ok;
    if ((l > 5 && !SDL_strcasecmp(path + l - 5, ".gltf")) || (l > 4 && !SDL_strcasecmp(path + l - 4, ".glb"))) {
        return mesh_gltf(path, out, err, errcap, note, notecap);
    }
    if (l > 4 && !SDL_strcasecmp(path + l - 4, ".fbx")) {
        return mesh_fbx(path, out, err, errcap, note, notecap);
    }
    if (l > 4 && !SDL_strcasecmp(path + l - 4, ".vox")) return mesh_vox(path, out, err, errcap);
    if (l > 10 && !SDL_strcasecmp(path + l - 10, ".landscape")) return mesh_land(path, out, err, errcap);
    if (l > 8 && !SDL_strcasecmp(path + l - 8, ".foliage")) return mesh_foliage(path, out, err, errcap);
    char *text = SDL_LoadFile(path, NULL);
    ok = text && mesh_obj(text, out, err, errcap);
    if (!text) snprintf(err, errcap, "%s", SDL_GetError());
    SDL_free(text);
    return ok;
}

void mesh_data_free(mesh_data *m) {
    anim_free(m->anim);
    free(m->tex);
    free(m->v); free(m->i);
    memset(m, 0, sizeof *m);
}

#if defined(_MSC_VER) && !defined(__clang__)
#pragma optimize("", on)
#endif
