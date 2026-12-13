// ui2d_rd.c: ui2d through rd (ui2d_rd.h)
#include "ui2d_rd.h"
#include "font.h"
#include <SDL3/SDL.h>
#include <string.h>

_Static_assert(sizeof(ui2d_vertex) == sizeof(rd_vtx), "ui2d_vertex and rd_vtx: the same layout");

void ui2d_rd_draw(rd_backend *rd, rd_target t, const ui2d_ctx *u, int w, int h, const float *clear) {
    int nc = 0;
    const ui2d_cmd *cmd = ui2d_commands(u, &nc);
    const ui2d_vertex *v = ui2d_vertices(u, NULL);
    rd_item stack[64], *items = nc <= 64 ? stack : SDL_malloc(sizeof *items * (size_t)nc);
    int n = 0;
    for (int i = 0; i < nc; i++) {
        if (!cmd[i].count) continue;
        rd_item *it = &items[n++];
        memset(it, 0, sizeof *it);
        it->v = (const rd_vtx *)(v + cmd[i].first);
        it->count = cmd[i].count;
        float xf[6] = { 2.0f / (float)w, 0, -1, 0, -2.0f / (float)h, 1 };   // (pixels, y down -> clip space)
        memcpy(it->xform, xf, sizeof xf);
        it->image = (rd_image){ (uint32_t)cmd[i].texture };
        it->smooth = true;
    }
    rd_pass p = { .target = t, .clear = clear != NULL, .items = items, .count = n };
    if (clear) memcpy(p.clear_rgba, clear, sizeof p.clear_rgba);
    rd->pass(rd, &p);
    if (items != stack) SDL_free(items);
}

static bool ui2d_rd__glyph(void *user, uint32_t cp, ui2d_glyph *g) {
    font_quad q;
    float adv;
    if (cp > 0x7fffffff || !font_glyph((const font *)user, (int)cp, &q, &adv)) return false;
    *g = (ui2d_glyph){ q.x0, q.y0, q.x1, q.y1, q.u0, q.v0, q.u1, q.v1, adv };
    return true;
}

static bool ui2d_rd__glyph_sub(void *user, uint32_t cp, int sub, ui2d_glyph *g) {
    font_quad q;
    float adv;
    if (cp > 0x7fffffff || !font_glyph_sub((const font *)user, (int)cp, sub, &q, &adv)) return false;
    *g = (ui2d_glyph){ q.x0, q.y0, q.x1, q.y1, q.u0, q.v0, q.u1, q.v1, adv };
    return true;
}
static float ui2d_rd__kern(void *user, uint32_t a, uint32_t b) { return a > 0x7fffffff || b > 0x7fffffff ? 0 : font_kern((const font *)user, (int)a, (int)b); }
static void ui2d_rd__screen(font *f, ui2d_font *out) {   // (the editor's: crisp, kerned)
    out->glyph_sub = ui2d_rd__glyph_sub; out->kern = ui2d_rd__kern; out->subs = font_subs(f);
}
bool ui2d_rd_font_ui(assets *a, const char *path, int px, int first, int count, bool em, ui2d_font *out) {
    font *f = font_get_ui(a, path, px, first, count, em);
    if (!f) return false;
    int bpx;
    float asc, line;
    font_metrics(f, &bpx, &asc, &line);
    *out = (ui2d_font){ f, font_image(f).id, (float)bpx, asc, line, ui2d_rd__glyph };
    ui2d_rd__screen(f, out);
    return true;
}
bool ui2d_rd_font(assets *a, const char *file, bool disk, int px, ui2d_font *out) {
    font *f = disk ? font_get_file(a, file, px) : font_get(a, file, px);
    if (!f) return false;
    int bpx;
    float asc, line;
    font_metrics(f, &bpx, &asc, &line);
    *out = (ui2d_font){ f, font_image(f).id, (float)bpx, asc, line, ui2d_rd__glyph };
    if (disk) ui2d_rd__screen(f, out);
    return true;
}

bool ui2d_rd_font_range(assets *a, const char *path, int px, int first, int count, ui2d_font *out) {
    font *f = font_get_range(a, path, px, first, count);
    if (!f) return false;
    int bpx;
    float asc, line;
    font_metrics(f, &bpx, &asc, &line);
    *out = (ui2d_font){ f, font_image(f).id, (float)bpx, asc, line, ui2d_rd__glyph };
    ui2d_rd__screen(f, out);
    return true;
}

// editor/ui2d/fonts/<name>: where it is (beside the program, or one folder up: a build's), into out; false: not there
bool ui2d_rd_font_path(const char *name, char *out, int cap) {
    const char *base = SDL_GetBasePath();
    const char *tries[] = { "editor/ui2d/fonts/", "../editor/ui2d/fonts/", "fonts/" };
    for (int i = 0; i < 3; i++) {
        SDL_snprintf(out, (size_t)cap, "%s%s%s", base ? base : "", tries[i], name);
        SDL_PathInfo info;
        if (SDL_GetPathInfo(out, &info)) return true;
    }
    return false;
}

bool ui2d_rd_default_font(assets *a, int px, ui2d_font *out) {
    const char *base = SDL_GetBasePath();
    const char *tries[] = { "editor/ui2d/fonts/Inter-Medium.ttf", "../editor/ui2d/fonts/Inter-Medium.ttf", "fonts/Inter-Medium.ttf" };
    for (int i = 0; i < 3; i++) {
        char p[1400];
        SDL_snprintf(p, sizeof p, "%s%s", base ? base : "", tries[i]);
        SDL_PathInfo info;
        if (SDL_GetPathInfo(p, &info) && ui2d_rd_font(a, p, true, px, out)) return true;
    }
    return false;
}
bool ui2d_rd_world_font(assets *a, const char *file, int px, ui2d_font *out) {
    font *f = NULL;
    if (file && *file && file[0] == '/') f = font_get(a, file, px);
    if (!f) {
        const char *base = SDL_GetBasePath();
        const char *tries[] = { "editor/ui2d/fonts/Inter-Medium.ttf", "../editor/ui2d/fonts/Inter-Medium.ttf", "fonts/Inter-Medium.ttf" };
        for (int i = 0; i < 3 && !f; i++) {
            char p[1400];
            SDL_PathInfo info;
            SDL_snprintf(p, sizeof p, "%s%s", base ? base : "", tries[i]);
            if (SDL_GetPathInfo(p, &info)) f = font_get_file(a, p, px);
        }
    }
    if (!f) return false;
    int bpx;
    float asc, line;
    font_metrics(f, &bpx, &asc, &line);
    *out = (ui2d_font){ f, font_image(f).id, (float)bpx, asc, line, ui2d_rd__glyph };
    return true;
}
