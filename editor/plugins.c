// plugins.c: editor plugins (see plugins.h)
#include "plugins.h"
#include "engine/watch.h"
#include "engine/particles.h"
#include "engine/sfxr.h"
#include "engine/atlas.h"
#include "engine/image.h"
#include "engine/tilemap.h"
#include "engine/audio.h"
#include "engine/3rd/c2/c2.h"
#include "engine/draw3d.h"
#include "engine/assets.h"
#include "engine/components.h"
#include "engine/clipevents.h"
#include "engine/meshes.h"
#include "engine/value.h"
#include "engine/flock.h"
#include "engine/landscape.h"
#include "engine/foliage.h"
#include "engine/soundgraph.h"
#include "engine/bullets.h"
#include "engine/ui2d_rd.h"
#include "engine/font.h"
#include "ui2d/ui2d_graph.h"
#include "ux/ux_code.h"
#include "engine/codegraph.h"
#include "engine/cgscope.h"
#include "engine/options.h"
#include "engine/review.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct plug {
    plugin_info info;
    C2 *c2;
    SDL_Time mtime;                       // its folder's newest file
    const char *(*files)(void);
    void *(*open)(const char *);
    bool (*tab_ux)(ux *, void *, ui2d_rect);   // (its tab on our widgets, editor/ux: this one, if it has both)
    bool (*inspector_ux)(ux *, void *);   // (what's picked in its tab, in the Inspector: false, nothing)
    void (*doc_menu_ux)(ux *, void *);    // (its document's items in the Plugins menu, while it's in view: Play, New seed...)
    void (*goto_pos)(void *, int);        // (what stands at a byte of the code)
    int (*where_pos)(void *);             // (the byte of what's picked, -1)
    void (*goto_line)(void *, int);       // (the code's line: its part in sight; a graph's node)
    bool (*save)(void *, const char *);
    void (*close)(void *);
    void (*menu)(ux *);                   // menu_ux: its items in the Plugins menu
    SDL_AtomicInt claim;                  // (compiled on a worker: 1 taken, by a worker or the main thread)
    SDL_AtomicInt built;                  // (1: its build done, its finish (on the main thread) waiting)
    bool queued;                          // (in the workers' queue: claim decides who builds it)
    int first;                            // (the queue's order: 0 needed first (a menu, the world's files), 1 the rest)
    char err[1024];                       // (its build's error, "" none)
} plug;

struct plugins {
    char dir[1024];                       // plugins/ ("": none)
    char c2_dir[1024];
    char world_dir[1024];
    plug **p;                             // (pointers: documents keep theirs while the array grows)
    int n;
    Uint64 polled;
    unsigned watched;                     // (watch.h: plugins/ as of then)
    bool lazy;                            // compiled when needed (the editor's), not when found
    SDL_Thread *workers[8]; int nworkers;  // compiling plugins at once (C² 1.0.4: an instance a thread), the needed ones first
    plug **queue; int nqueue;
    bool started;                         // (the workers started once: lazy, when the world is known)
    SDL_AtomicInt next;
};

struct plugin_doc {
    plugins *ps;
    plug *p;
    char path[1024];
    void *doc;
    bool opened, dirty;
};

static plug *current;                     // the plugin being called (ed_log's name)
static plugins *g_ps;                     // (ed_world_dir's)

// ---- the editor's functions, for plugins ---------------------------------------------------------------------

static void ed_log(const char *text) { SDL_Log("%s: %s", current ? current->info.name : "plugin", text ? text : ""); }
static const char *ed_world_dir(void) { return g_ps ? g_ps->world_dir : ""; }
static double ed_now(void) { return SDL_GetTicksNS() / 1e9; }
static unsigned ed_random(void) {          // a random number, other every launch (seeded from the clock: dice, New seed)
    static Uint64 s;
    if (!s) { SDL_Time t = 0; SDL_GetCurrentTime(&t); s = (Uint64)t ^ SDL_GetPerformanceCounter() ^ 0x9E3779B97F4A7C15ull; }
    s ^= s << 13; s ^= s >> 7; s ^= s << 17;
    return (unsigned)(s >> 16);
}
static const char *ed_plugin_dir(void) { return current ? current->info.dir : ""; }
static bool ed_copy_file(const char *from, const char *to) {
    size_t n = 0;
    void *d = SDL_LoadFile(from, &n);
    bool ok = d && SDL_SaveFile(to, d, n);
    SDL_free(d);
    return ok;
}
static double ed_file_time(const char *path) {   // seconds since 1970 it last changed (0: no file)
    SDL_PathInfo info;
    return path && SDL_GetPathInfo(path, &info) ? (double)info.modify_time / 1e9 : 0;
}
static void ed_review_file(char *out, int cap) {   // the world's game.review (beside it: <world>.review/), absolute
    char d[1300] = "";
    const char *w = ed_world_dir();
    if (w[0] && w[0] != '/' && !(w[1] == ':')) { char *cwd = SDL_GetCurrentDirectory(); SDL_snprintf(d, sizeof d, "%s%s", cwd ? cwd : "", w); SDL_free(cwd); }
    else SDL_strlcpy(d, w, sizeof d);
    char r[1400];
    review_dir_of(d, r, sizeof r);
    SDL_snprintf(out, cap, "%s/game.review", r);
}
static char g_open[1024];                 // ed_open's file, for the editor to open (plugins_take_open)
static void ed_open(const char *path) {
    if (!path || !*path) return;
    if (path[0] == '/' && !strncmp(path, "/assets/", 8) && g_ps) SDL_snprintf(g_open, sizeof g_open, "%s%s", g_ps->world_dir, path);   // (a world path)
    else if (path[0] == '/' || (path[0] && path[1] == ':')) SDL_strlcpy(g_open, path, sizeof g_open);
    else if (g_ps) SDL_snprintf(g_open, sizeof g_open, "%s/assets/%s", g_ps->world_dir, path);   // (under assets/)
}

// files and JSON5 for plugins (their formats: value.h's JSON5, read and written canonically)
// the files in a folder ending in .ext (not under it), sorted: their names, a line each (ed_free it; NULL: none)
static int ed_list__cmp(const void *a, const void *b) { return SDL_strcasecmp(*(char *const *)a, *(char *const *)b); }
static char *ed_list_files(const char *dir, const char *ext) {
    char pat[300];
    SDL_snprintf(pat, sizeof pat, "*.%s", ext ? ext : "*");
    int n = 0;
    char **names = dir && dir[0] ? SDL_GlobDirectory(dir, pat, SDL_GLOB_CASEINSENSITIVE, &n) : NULL;
    if (!names || n <= 0) { SDL_free(names); return NULL; }
    qsort(names, (size_t)n, sizeof *names, ed_list__cmp);
    size_t len = 1;
    for (int i = 0; i < n; i++) len += strlen(names[i]) + 1;
    char *out = malloc(len), *p = out;
    for (int i = 0; out && i < n; i++) { size_t l = strlen(names[i]); memcpy(p, names[i], l); p += l; *p++ = '\n'; }
    if (out) *p = 0;
    SDL_free(names);
    return out;
}
static char *ed_read_file(const char *path, int *len) {   // the file, NUL-terminated (ed_free it); NULL: can't
    size_t n = 0;
    char *t = path ? SDL_LoadFile(path, &n) : NULL;
    if (len) *len = t ? (int)n : 0;
    if (!t) return NULL;
    char *c = malloc(n + 1);              // (SDL's memory: copied into the engine's, which ed_free frees)
    memcpy(c, t, n);
    c[n] = 0;
    SDL_free(t);
    return c;
}
static bool ed_write_file(const char *path, const void *data, int len) {   // written whole: a copy, then put in its place
    if (!path || len < 0) return false;
    char tmp[1100];
    SDL_snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (!SDL_SaveFile(tmp, data, (size_t)len)) return false;
    SDL_RemovePath(path);
    return SDL_RenamePath(tmp, path);
}
static double ed_num(const value *o, const char *k, double def) { const value *v = value_get(o, k); return v && v->kind == V_NUM ? v->n : def; }
static const char *ed_str(const value *o, const char *k, const char *def) { const value *v = value_get(o, k); return v && v->kind == V_STR ? v->s : def; }
static bool ed_bool(const value *o, const char *k, bool def) { const value *v = value_get(o, k); return v && v->kind == V_BOOL ? v->b : def; }

static char g_goto[1024], g_code_file[1024];   // ed_code_goto's file and line (plugins_take_goto); the Code panel's file
static int g_goto_line;
static bool g_code_dirty;
static bool ed_code_dirty(void) { return g_code_dirty; }
static code *g_code;                      // (the systems: breakpoints)
void plugins_set_code(code *c) { g_code = c; }
// whether a C² text compiles (the node graph's edits are kept only if the code still reads): "" yes, else the first
// error. Compiled as a system is (its includes: the engine's, the world's lib/), in a C² of its own, then dropped
// after an edit, every name the edit didn't touch still means the same declaration (cgscope.h: Replay's
// same_bindings) -> "" or what would change ("count at line 12 would mean another count")
static const char *ed_names_check(const char *a, int alen, const char *b, int blen) {
    static char out[300];
    out[0] = 0;
    if (!a || !b) return out;
    cg_scope sa, sb;
    cg_posmap pm;
    if (!cg_scope_build(&sa, a, alen)) return out;
    if (!cg_scope_build(&sb, b, blen)) { cg_scope_free(&sa); return out; }
    int bad = -1;
    if (cg_posmap_texts(&pm, a, alen, b, blen) && !cg_same_bindings(&sa, &sb, &pm, NULL, 0, &bad) && bad >= 0) {
        int line = 1, e = bad;
        for (int i = 0; i < bad && i < alen; i++) line += a[i] == '\n';
        while (e < alen && (SDL_isalnum((unsigned char)a[e]) || a[e] == '_')) e++;
        int d = cg_scope_at(&sa, bad);
        if (d >= 0) {
            int dl = 1;
            for (int i = 0; i < sa.decls[d].pos && i < alen; i++) dl += a[i] == '\n';
            SDL_snprintf(out, sizeof out, "%.*s at line %d would no longer mean the one declared at line %d", e - bad, a + bad, line, dl);
        } else SDL_snprintf(out, sizeof out, "%.*s at line %d would mean a name of the file's instead of the outside one", e - bad, a + bad, line);
    }
    cg_posmap_free(&pm);
    cg_scope_free(&sa); cg_scope_free(&sb);
    return out;
}
static char *ed_rename(const char *src, int len, int decl_pos, const char *name, int *out_len, char *why, int whycap) { return cg_rename(src, len, decl_pos, name, out_len, why, whycap); }
static int ed_decl_named(const char *src, int len, int from, int to, const char *name) { return cg_decl_named(src, len, from, to, name); }
static char *ed_rewire(const char *src, int len, int from, int to, const char *name, int old_decl, int new_decl, int *out_len, char *why, int whycap) { return cg_rewire(src, len, from, to, name, old_decl, new_decl, out_len, why, whycap); }
static char *ed_unwire(const char *src, int len, int from, int to, const char *name, int old_decl, int *out_len, char *why, int whycap) { return cg_unwire(src, len, from, to, name, old_decl, out_len, why, whycap); }
static int ed_read_decl(const char *src, int len, int from, int to, const char *name) { return cg_read_decl(src, len, from, to, name); }
// the Add menu's library (Replay's runtime/meta: the API by section): replay.c2's [[export]] functions, in the
// sections its comments head ("// the world", "// input: ..."), each with a call to add (its parameters as
// placeholders: w, the node's name, "", 0, false)
typedef struct ed_libitem { char cat[48], label[96], code[200], name[64], tip[400]; } ed_libitem;   // (tip: its declaration and its comment)
static ed_libitem *g_lib; static int g_nlib = -1;
static void ed_library_read(void) {
    g_nlib = 0;
    const char *eng = g_code ? code_engine_dir(g_code) : NULL;
    char path[1100];
    if (eng) SDL_snprintf(path, sizeof path, "%s/replay.c2", eng);
    else { const char *b = SDL_GetBasePath(); SDL_snprintf(path, sizeof path, "%seditor/engine/c2/replay.c2", b ? b : ""); }
    size_t n = 0;
    char *t = SDL_LoadFile(path, &n);
    if (!t) { g_nlib = -1; return; }
    char cat[48] = "the world";
    bool blank = true;
    int cap = 0;
    for (char *l = t; l && *l;) {
        char *e = strchr(l, '\n');
        if (e) *e = 0;
        char *p = l;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == '\r') blank = true;
        else if (p[0] == '/' && p[1] == '/') {
            if (blank && p[2] == ' ') {   // (a section's heading: its words up to a ':' or '(')
                int k = 0;
                for (const char *q = p + 3; *q && *q != ':' && *q != '(' && *q != '\r' && k < 44; q++) cat[k++] = *q;
                while (k && cat[k - 1] == ' ') k--;
                cat[k] = 0;
            }
            blank = false;
        } else {
            blank = false;
            const char *ex = strstr(p, "[[export]]"), *paren = strchr(p, '(');
            if (ex && paren && !strstr(p, "typedef")) {
                const char *nm = paren;
                while (nm > p && nm[-1] == ' ') nm--;
                const char *ne = nm;
                while (nm > p && (SDL_isalnum((unsigned char)nm[-1]) || nm[-1] == '_')) nm--;
                const char *rt = ex + 10;
                while (*rt == ' ') rt++;
                char ret[48], name[64];
                SDL_snprintf(ret, sizeof ret, "%.*s", (int)(nm - rt), rt);
                for (int k = (int)strlen(ret) - 1; k >= 0 && ret[k] == ' '; k--) ret[k] = 0;
                SDL_snprintf(name, sizeof name, "%.*s", (int)(ne - nm), nm);
                const char *close = strchr(paren, ')');
                char args[160] = "";
                int al = 0;
                for (const char *a = paren + 1; close && a < close && al < 150;) {   // (each parameter: a placeholder by type)
                    const char *b = a;
                    while (b < close && *b != ',') b++;
                    const char *pe = b, *pn = b;
                    while (pn > a && (SDL_isalnum((unsigned char)pn[-1]) || pn[-1] == '_')) pn--;
                    char ty[64];
                    SDL_snprintf(ty, sizeof ty, "%.*s", (int)(pn - a), a);
                    const char *ph;
                    char own[40];
                    SDL_snprintf(own, sizeof own, "%.*s", (int)(pe - pn), pn);
                    if (strstr(ty, "rp_world")) ph = "w";
                    else if (strstr(ty, "char") && strchr(ty, '*')) ph = "\"\"";
                    else if (strchr(ty, '*')) ph = own;
                    else if (strstr(ty, "bool")) ph = "false";
                    else if (!strcmp(ty, "void") || !ty[0]) ph = NULL;
                    else ph = "0";
                    if (ph) al += SDL_snprintf(args + al, sizeof args - (size_t)al, "%s%s", al ? ", " : "", ph);
                    a = b + 1;
                    while (a < close && *a == ' ') a++;
                }
                if (g_nlib == cap) { cap = cap ? cap * 2 : 128; g_lib = SDL_realloc(g_lib, sizeof *g_lib * (size_t)cap); }
                ed_libitem *it = &g_lib[g_nlib++];
                SDL_strlcpy(it->cat, cat, sizeof it->cat);
                SDL_strlcpy(it->name, name, sizeof it->name);
                {                         // (its tip: the declaration, its comment after it, its section)
                    const char *semi = close ? strchr(close, ';') : NULL, *cm = semi ? strstr(semi, "//") : NULL;
                    char decl[240];
                    SDL_snprintf(decl, sizeof decl, "%.*s", semi ? (int)(semi - rt) : (int)strlen(rt), rt);
                    if (cm) { cm += 2; while (*cm == ' ') cm++; }
                    SDL_snprintf(it->tip, sizeof it->tip, "%s;%s%s\n// %s", decl, cm && *cm ? "\n// " : "", cm && *cm ? cm : "", cat);   // (as C: coloured as code)
                    for (char *c = it->tip; *c; c++) if (*c == '\r') *c = ' ';
                }
                SDL_snprintf(it->label, sizeof it->label, "%s(%s)%s%s", name, args, strcmp(ret, "void") ? " -> " : "", strcmp(ret, "void") ? ret : "");
                if (!strcmp(ret, "void")) SDL_snprintf(it->code, sizeof it->code, "%s(%s)", name, args);
                else SDL_snprintf(it->code, sizeof it->code, "%s%s%s = %s(%s)", ret, ret[strlen(ret) - 1] == '*' ? "" : " ", strncmp(name, "rp_", 3) ? name : name + 3, name, args);
            }
        }
        l = e ? e + 1 : NULL;
    }
    SDL_free(t);
}
bool plugins_library_tip(const char *name, char *out, int cap) {
    if (g_nlib < 0) ed_library_read();
    if (!name || !*name) return false;
    for (int i = 0; i < g_nlib; i++) if (!strcmp(g_lib[i].name, name)) { SDL_strlcpy(out, g_lib[i].tip, (size_t)cap); return true; }
    return false;
}
// a C or C² function's declaration by its name (sqrt: "double sqrt(double x)"), from the compiler itself (C2_signature:
// 1.0.7): an instance of its own, an empty program compiled in it once, at the first asked for
bool plugins_c2_tip(const char *name, char *out, int cap) {
    static C2 *c2;
    static bool tried;
    if (!name || !*name || cap < 2) return false;
    if (!tried) {
        tried = true;
        c2 = C2_new();
        if (c2) {
            const char *eng = g_code ? code_engine_dir(g_code) : NULL;
            char rt[1100];
            if (eng) { SDL_snprintf(rt, sizeof rt, "%s/../3rd/c2", eng); C2_include_dir(c2, rt); }
            C2_set_lazy(c2, 1);
            const char *err = C2_compile(c2, "tips.c2", "int main() { return 0; }\n");
            if (*err) { SDL_Log("doc tips: %s", err); C2_delete(c2); c2 = NULL; }
        }
    }
    const char *sig = c2 ? C2_signature(c2, name) : NULL;
    if (!sig || !*sig) return false;
    SDL_strlcpy(out, sig, (size_t)cap);
    return true;
}
static int ed_library_tip(const char *name, char *out, int cap) { return plugins_library_tip(name, out, cap) || plugins_c2_tip(name, out, cap); }
static int ed_library(int i, char *cat, int ccap, char *label, int lcap, char *code, int kcap) {   // -> 1: the i-th (0 past the end)
    if (g_nlib < 0) ed_library_read();
    if (i < 0 || i >= g_nlib) return 0;
    if (cat) SDL_strlcpy(cat, g_lib[i].cat, (size_t)ccap);
    if (label) SDL_strlcpy(label, g_lib[i].label, (size_t)lcap);
    if (code) SDL_strlcpy(code, g_lib[i].code, (size_t)kcap);
    return 1;
}
static const char *ed_code_check(const char *path, const char *text, int len) {
    static char out[600];
    out[0] = 0;
    if (!text) return "no text";
    const char *dot = path ? strrchr(path, '.') : NULL;
    if (!dot || (SDL_strcasecmp(dot, ".c2") && SDL_strcasecmp(dot, ".c"))) return out;   // (headers and the rest: not checked)
    C2 *c2 = C2_new();
    if (!c2) return out;
    C2_set_lazy(c2, 1);
    code_add_symbols(c2);
    const char *eng = g_code ? code_engine_dir(g_code) : NULL, *lib = g_code ? code_lib_dir(g_code) : NULL;
    if (eng) {
        char rt[1100];
        C2_include_dir(c2, eng);
        SDL_snprintf(rt, sizeof rt, "%s/../3rd/c2", eng);
        C2_include_dir(c2, rt);
    }
    if (lib) C2_include_dir(c2, lib);
    char *t = SDL_malloc((size_t)len + 1);
    if (!t) { C2_delete(c2); return out; }
    SDL_memcpy(t, text, (size_t)len); t[len] = 0;
    const char *err = C2_compile(c2, path, t);
    if (err && *err) {
        const char *e = err, *base = strrchr(path, '/');
        int l = 0;
        while (e[l] && e[l] != '\n' && l < (int)sizeof out - 1) l++;
        SDL_snprintf(out, sizeof out, "%.*s", l, e);
        (void)base;
    }
    SDL_free(t);
    C2_delete(c2);
    return out;
}

// the node graph's diagnostics (NODEGRAPH_PARITY 9): C²'s errors and warnings, with their lines, and from the scope
// map (cgscope.h) locals never read and names hiding another: "LINE e|w message" lines (e an error, w a warning)
static const char *ed_diagnostics(const char *path, const char *text, int len) {
    static char *out;
    static int cap;
    int k = 0;
    #define ED_DIAG(...) do { int need = SDL_snprintf(NULL, 0, __VA_ARGS__) + 1; if (k + need >= cap) { cap = (k + need) * 2 + 256; out = SDL_realloc(out, (size_t)cap); } k += SDL_snprintf(out + k, (size_t)(cap - k), __VA_ARGS__); } while (0)
    if (!out) { cap = 256; out = SDL_malloc((size_t)cap); }
    out[0] = 0;
    if (!text) return out;
    const char *dot = path ? strrchr(path, '.') : NULL;
    if (dot && (!SDL_strcasecmp(dot, ".c2") || !SDL_strcasecmp(dot, ".c"))) {
        C2 *c2 = C2_new();
        if (c2) {
            C2_set_lazy(c2, 1);
            code_add_symbols(c2);
            const char *eng = g_code ? code_engine_dir(g_code) : NULL, *lib = g_code ? code_lib_dir(g_code) : NULL;
            if (eng) { char rt[1100]; C2_include_dir(c2, eng); SDL_snprintf(rt, sizeof rt, "%s/../3rd/c2", eng); C2_include_dir(c2, rt); }
            if (lib) C2_include_dir(c2, lib);
            char *t = SDL_malloc((size_t)len + 1);
            if (t) {
                SDL_memcpy(t, text, (size_t)len); t[len] = 0;
                C2_compile(c2, path, t);
                const char *all = C2_errors(c2), *base = strrchr(path, '/');
                base = base ? base + 1 : path;
                for (const char *l = all ? all : ""; *l;) {   // ("file:LINE: error: what", its own file's only)
                    const char *e = strchr(l, '\n');
                    int n = e ? (int)(e - l) : (int)strlen(l);
                    char line[600];
                    SDL_snprintf(line, sizeof line, "%.*s", n, l);
                    char *f = strstr(line, base);
                    char *colon = f ? strchr(f + strlen(base), ':') : NULL;
                    if (f && colon && colon == f + strlen(base) && SDL_isdigit((unsigned char)colon[1])) {
                        int ln = SDL_atoi(colon + 1);
                        char *rest = strchr(colon + 1, ':');
                        rest = rest ? rest + 1 : colon + 1;
                        while (*rest == ' ') rest++;
                        bool warn = !SDL_strncmp(rest, "warning", 7);
                        char *msg = strchr(rest, ':');
                        msg = msg && (warn || !SDL_strncmp(rest, "error", 5)) ? msg + 1 : rest;
                        while (*msg == ' ') msg++;
                        ED_DIAG("%d %c %s\n", ln, warn ? 'w' : 'e', msg);
                    }
                    l += n + (e ? 1 : 0);
                }
                SDL_free(t);
            }
            C2_delete(c2);
        }
    }
    cg_scope sc;
    if (cg_scope_build(&sc, text, len)) {
        for (int i = 0; i < sc.ndecls; i++) {
            const cg_decl *d = &sc.decls[i];
            int ln = 1;
            for (int q = 0; q < d->pos && q < len; q++) ln += text[q] == '\n';
            if (d->kind == CGD_LOCAL && d->nrefs == 0 && d->name[0] != '_') ED_DIAG("%d w %s is never used\n", ln, d->name);
            if ((d->kind == CGD_LOCAL || d->kind == CGD_PARAM) && d->shadows >= 0 && d->shadows < sc.ndecls) {
                int sl = 1;
                for (int q = 0; q < sc.decls[d->shadows].pos && q < len; q++) sl += text[q] == '\n';
                ED_DIAG("%d w %s hides the one declared at line %d\n", ln, d->name, sl);
            }
        }
        cg_scope_free(&sc);
    }
    return out;
    #undef ED_DIAG
}

static struct { char path[512]; int line; } g_graph_bp[64];   // (breakpoints set from a plugin's view, the node graph's: a hit brings its tab in front)
static int g_ngraph_bp;
bool plugins_break_from_graph(const char *path, int line) {
    for (int i = 0; i < g_ngraph_bp; i++) if (g_graph_bp[i].line == line && code_break_same(g_graph_bp[i].path, path)) return true;
    return false;
}
static bool ed_break_toggle(const char *path, int line) {   // -> on now
    if (!g_code) return false;
    bool on = !code_break_has(g_code, path, line);
    code_break_set(g_code, path, line, on);
    for (int i = 0; i < g_ngraph_bp; i++) if (g_graph_bp[i].line == line && code_break_same(g_graph_bp[i].path, path)) { g_graph_bp[i] = g_graph_bp[--g_ngraph_bp]; break; }
    if (on) {
        if (g_ngraph_bp == 64) { memmove(g_graph_bp, g_graph_bp + 1, sizeof g_graph_bp[0] * 63); g_ngraph_bp--; }
        SDL_strlcpy(g_graph_bp[g_ngraph_bp].path, path, sizeof g_graph_bp[0].path);
        g_graph_bp[g_ngraph_bp++].line = line;
    }
    return on;
}
// what a plugin remembers about a file between sessions: replay.ini's [what], "N = <file> @ <text>" (a line; text: no newline)
static char g_keep_ini[1024];
void plugins_set_keep(const char *ini) { SDL_strlcpy(g_keep_ini, ini ? ini : "", sizeof g_keep_ini); }
static bool keep_line(const char *line, char *file, size_t cap, const char **text) {   // one of them read
    const char *v = strchr(line, '='), *at = v ? strstr(v, " @ ") : NULL;
    if (!at) return false;
    v++;
    while (*v == ' ') v++;
    SDL_snprintf(file, cap, "%.*s", (int)(at - v), v);
    *text = at + 3;
    return true;
}
static char *ed_kept(const char *what, const char *path) {   // -> what ed_keep was given (ed_free it; NULL: nothing)
    static char lines[256][1024];
    if (!g_keep_ini[0]) return NULL;
    char rel[1024], f[1024];
    const char *t;
    ini_path_store(g_keep_ini, path, rel, sizeof rel);
    int n = ini_read(g_keep_ini, what, lines, 256);
    for (int i = 0; i < n; i++) if (keep_line(lines[i], f, sizeof f, &t) && !strcmp(f, rel)) { size_t l = strlen(t) + 1; char *o = malloc(l); memcpy(o, t, l); return o; }
    return NULL;
}
static void ed_keep(const char *what, const char *path, const char *text) {   // ("": forgotten). The newest first, 200 files at most
    static char lines[256][1024], out[201][1100];
    const char *ps[201];
    if (!g_keep_ini[0]) return;
    char rel[1024], f[1024];
    const char *t;
    ini_path_store(g_keep_ini, path, rel, sizeof rel);
    int n = ini_read(g_keep_ini, what, lines, 256), k = 0;
    if (text && text[0]) { SDL_snprintf(out[k], sizeof out[k], "%d = %s @ %.700s", k + 1, rel, text); ps[k] = out[k]; k++; }
    for (int i = 0; i < n && k < 200; i++) if (keep_line(lines[i], f, sizeof f, &t) && strcmp(f, rel)) { SDL_snprintf(out[k], sizeof out[k], "%d = %s @ %s", k + 1, f, t); ps[k] = out[k]; k++; }
    ini_write(g_keep_ini, what, ps, k);
}
static bool ed_break_has(const char *path, int line) { return g_code && code_break_has(g_code, path, line); }
// the probe: what a file's code did in the last tick (asked for each frame a graph of it is shown: recorded from then on)
static int ed_probe(const char *path, const char *src, int len) { return g_code && src ? code_probe(g_code, path, src, len) : 0; }   // 1 recorded, 0 nothing (yet), -1 it runs another text
static int ed_probe_count(const char *path, int line) { return g_code ? code_probe_count(g_code, path, line) : 0; }
static int ed_probe_value(const char *path, int line, const char *name, char *out, int cap) { return g_code && code_probe_value(g_code, path, line, name, out, cap); }
static int ed_probe_local(const char *path, int line, int i, char *out, int cap) { return g_code && code_probe_local(g_code, path, line, i, out, cap); }
static bool ed_stopped(const char *path, int *line) {   // stopped at a breakpoint in that file? its line
    char f[1024];
    int l = 0;
    if (!g_code || !code_stopped(g_code, f, sizeof f, &l) || !code_break_same(f, path)) return false;
    if (line) *line = l;
    return true;
}
static void ed_code_goto(const char *path, int line) { if (path && *path) { SDL_strlcpy(g_goto, path, sizeof g_goto); g_goto_line = line; } }
static const char *ed_code_file(void) { return g_code_file; }
static int g_code_line;
void plugins_set_code_line(int line) { g_code_line = line; }
static int ed_code_line(void) { return g_code_line; }
static int g_code_pos;
void plugins_set_code_pos(int pos) { g_code_pos = pos; }
static int ed_code_pos(void) { return g_code_pos; }
static void ed_clipboard_set(const char *text) { SDL_SetClipboardText(text ? text : ""); }
static char *ed_clipboard_get(void) {   // (ed_free it: the engine's memory)
    char *t = SDL_GetClipboardText();
    size_t n = t ? strlen(t) : 0;
    char *o = t ? malloc(n + 1) : NULL;
    if (o) memcpy(o, t, n + 1);
    SDL_free(t);
    return o;
}
void plugins_set_code_file(const char *file, bool dirty) { SDL_strlcpy(g_code_file, file ? file : "", sizeof g_code_file); g_code_dirty = dirty; }
// a code file's text as the Code panel holds it (edits not saved yet included): the editor's, through these
static plugins_code_hooks g_code_hooks;
void plugins_set_code_hooks(const plugins_code_hooks *h) { if (h) g_code_hooks = *h; }
static char *ed_code_text(const char *path, int *len) {   // (in the Code panel: its text; else the file's; ed_free it)
    char *t = g_code_hooks.text && path ? g_code_hooks.text(g_code_hooks.user, path) : NULL;
    if (t) { if (len) *len = (int)strlen(t); return t; }
    return ed_read_file(path, len);
}
static bool ed_code_set(const char *path, const char *text) { return g_code_hooks.set && path && text && g_code_hooks.set(g_code_hooks.user, path, text); }
static int ed_code_version(const char *path) { return g_code_hooks.version && path ? g_code_hooks.version(g_code_hooks.user, path) : 0; }
static bool ed_code_unsaved(const char *path) { return g_code_hooks.unsaved && path && g_code_hooks.unsaved(g_code_hooks.user, path); }
static bool ed_code_save(const char *path) { return g_code_hooks.save && path && g_code_hooks.save(g_code_hooks.user, path); }
bool plugins_take_goto(plugins *ps, char *file, size_t cap, int *line) {
    (void)ps;
    if (!g_goto[0]) return false;
    SDL_strlcpy(file, g_goto, cap);
    *line = g_goto_line;
    g_goto[0] = 0;
    return true;
}

static void ed_open_url(const char *url) { if (url && *url && !SDL_OpenURL(url)) SDL_Log("plugin: can't open %s: %s", url, SDL_GetError()); }

static void report(plug *p, const char *crash);
static bool run(plug *p, int what, plugin_doc *d);

static rd_backend *g_rd;
static assets *g_as;
void plugins_set_render(rd_backend *rd, assets *a) { g_rd = rd; g_as = a; }

// ---- fonts: the editor's faces, baked at the shell's pixels a point -----------------------------------------------
static float shell_dpi = 1;
void plugins_shell_dpi(float dpi) { shell_dpi = dpi > 0 ? dpi : 1; }   // (the editor's shell: its pixels a point)
static ui2d_font view_fonts[8];
static int view_font_px[8], nview_fonts;
static assets *view_fonts_as;
static const ui2d_font *ed_view_font(int px) {   // the editor's UI font (Inter Medium) baked at px (in points: the screen's scale too)
    static int gen = -1;
    if (gen != font_generation() || g_as != view_fonts_as) { gen = font_generation(); view_fonts_as = g_as; nview_fonts = 0; }   // (another world's assets: baked again)
    int bake = (int)(px * shell_dpi + 0.5f);
    for (int i = 0; i < nview_fonts; i++) if (view_font_px[i] == bake) return &view_fonts[i];
    if (!g_as || nview_fonts >= 8) return nview_fonts ? &view_fonts[0] : NULL;
    if (!ui2d_rd_default_font(g_as, bake, &view_fonts[nview_fonts])) return NULL;
    view_font_px[nview_fonts] = bake;
    return &view_fonts[nview_fonts++];
}
float plugins_view_dpi(void) { return shell_dpi; }

const ui2d_font *plugins_face_font(int face, float size) {
    static const char *files[5] = { "Inter-Regular.ttf", "Inter-Medium.ttf", "Geist-Medium.ttf", "GeistMono.ttf", "Lucide.ttf" };
    static ui2d_font fonts[5][12];
    static int pxs[5][12], nf[5], gen = -1;
    static assets *as;
    if (gen != font_generation() || as != g_as) { gen = font_generation(); as = g_as; memset(nf, 0, sizeof nf); }   // (freed with another world's assets: baked again)
    if (face < 0 || face > 4 || !g_as) return NULL;
    float dpi = shell_dpi;
    int bake = (int)(size * dpi + 0.5f);
    for (int i = 0; i < nf[face]; i++) if (pxs[face][i] == bake) return &fonts[face][i];
    if (nf[face] >= 12) return &fonts[face][0];
    char path[1400];
    if (!ui2d_rd_font_path(files[face], path, sizeof path)) return NULL;
    bool ok = face == 4 ? ui2d_rd_font_ui(g_as, path, bake, 0xE038, 0xE597 - 0xE038, true, &fonts[face][nf[face]])
                        : ui2d_rd_font_ui(g_as, path, bake, 32, 0x2200 - 32, true, &fonts[face][nf[face]]);   // (an em at its size)
    if (!ok) return NULL;
    pxs[face][nf[face]] = bake;
    return &fonts[face][nf[face]++];
}

// ---- a 3D model's preview, for plugins (plugins/models): a world of its own (a camera, the model), drawn into a
// target of the editor's assets, shown as a ui2d image ------------------------------------------------------------
static world *pv;                         // (made at the first preview, kept)
static node_h pv_cam, pv_model;
static float pv_joints[256 * 2];          // the last preview's joints, on its picture (0..1), and their parents
static int pv_parent[256], pv_nj;
static void mesh_name(const char *path, char *out, size_t cap) { SDL_snprintf(out, cap, "file:%s", path ? path : ""); }
static const mesh_data *model_data(const char *path) {
    char name[1100];
    mesh_name(path, name, sizeof name);
    return g_as ? assets_mesh_data(g_as, name) : NULL;
}
static int ed_model_clips(const char *path) { const mesh_data *m = model_data(path); return m && m->anim ? m->anim->nclips : 0; }
static const char *ed_model_clip(const char *path, int i) {
    const mesh_data *m = model_data(path);
    return m && m->anim && i >= 0 && i < m->anim->nclips ? m->anim->clips[i].name : NULL;
}
static double ed_model_length(const char *path, int i) {
    const mesh_data *m = model_data(path);
    return m && m->anim && i >= 0 && i < m->anim->nclips ? m->anim->clips[i].duration : -1;
}
// its events at the clips' times (clipevents.h: <model>@events.json5): a clip's, their times and names (48 chars each)
static int ed_model_events(const char *path, int clip, double *t, char *names, int max) {
    static struct { char file[1300]; SDL_Time mtime; value v; } last;
    char file[1300], err[200];
    SDL_PathInfo info;
    clip_events_file(path, file, sizeof file);
    SDL_Time mt = SDL_GetPathInfo(file, &info) ? info.modify_time : 0;
    if (strcmp(last.file, file) || last.mtime != mt) {
        value_free(&last.v);
        SDL_strlcpy(last.file, file, sizeof last.file); last.mtime = mt;
        char *text = mt ? SDL_LoadFile(file, NULL) : NULL;
        if (text && !value_parse(text, &last.v, err, sizeof err)) SDL_Log("%s: %s", file, err);
        SDL_free(text);
    }
    clip_event ev[CLIP_EVENTS];
    int n = clip_events_of(&last.v, model_data(path), clip, ev, max < CLIP_EVENTS ? max : CLIP_EVENTS);
    for (int i = 0; i < n; i++) { t[i] = ev[i].t; SDL_strlcpy(names + i * 48, ev[i].name, 48); }
    return n;
}
static bool ed_model_event_set(const char *path, int clip, double t, const char *name, bool put) {
    char err[256];
    bool ok = clip_event_edit(path, model_data(path), clip, t, name, put, err, sizeof err);
    if (!ok && err[0]) SDL_Log("%s", err);
    return ok;
}
static const char *ed_model_about(const char *path) {   // "9426 vertices, 3142 triangles, ..." ("": not a model)
    static char s[256];
    const mesh_data *m = model_data(path);
    if (!m) return "";
    const mesh_anim *A = m->anim;
    SDL_snprintf(s, sizeof s, "%d vertices, %d triangles", m->nv, m->ni / 3);
    size_t l = strlen(s);
    if (A && A->njoints) l += SDL_snprintf(s + l, sizeof s - l, ", %d joints", A->njoints);
    if (A && A->nmorphs) l += SDL_snprintf(s + l, sizeof s - l, ", %d blend shapes", A->nmorphs);
    if (A && A->nclips) l += SDL_snprintf(s + l, sizeof s - l, ", %d clips", A->nclips);
    if (m->tex) SDL_snprintf(s + l, sizeof s - l, ", its picture %dx%d", m->tw, m->th);
    return s;
}
// the model drawn w x h pixels: turned yaw, pitch degrees, zoom (1: it fits), a clip (its number from 0; -1: the
// rest pose) t seconds in, looped; flags: 1 its edges (wireframe). -> the picture (0: none: not a model)
static rd_target pv_last;               // (ed_model's last picture: its target)
static bool ed_model(const char *path, int w, int h, float yaw, float pitch, float zoom, int clip, double t, int flags) {
    pv_nj = 0;
    const mesh_data *m = model_data(path);
    if (!m || !g_rd || w < 8 || h < 8) return 0;
    w = w > 2048 ? 2048 : w; h = h > 2048 ? 2048 : h;
    if (!pv) {                            // (the preview's world: once)
        pv = world_new();
        node_h root = world_root(pv);
        pv_cam = world_child(pv, root, "view", true);
        pv_model = world_child(pv, pv_cam, "model", true);
        char err[128];
        value v;
        value_parse("{ fov: 40, eye: [0, 1, 4], at: [0, 0, 0], clear: [30, 32, 40], ambient: [90, 92, 104], sun: { dir: [-0.5, -1, -0.6], color: [255, 248, 236] }, shadows: { size: 1024, area: 4 } }", &v, err, sizeof err);
        int kc = world_kind(pv, "camera3d", true);
        world_add(pv, pv_cam, kc);
        world_set_value(pv, pv_cam, kc, &v);
        value_free(&v);
        kinds k = components_kinds(pv);
        world_add(pv, pv_model, k.transform3d);
        world_add(pv, pv_model, k.mesh);
    }
    kinds k = components_kinds(pv);
    char name[1100];
    mesh_name(path, name, sizeof name);
    uint32_t nm = world_intern(pv, name);
    world_set(pv, pv_model, k.mesh, 0, &nm);
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    world_set(pv, pv_model, k.mesh, 1, white);
    bool wire = flags & 1;
    int wf = -1;                          // (mesh's "wire" field, by name)
    const schema *sch = world_schema(pv, k.mesh);
    for (int f = 0; sch && f < sch->nfields; f++) if (!strcmp(sch->fields[f].name, "wire")) wf = f;
    if (wf >= 0) world_set(pv, pv_model, k.mesh, wf, &wire);
    float ext = 0, s, p[3];               // its middle at the origin, its biggest side 2 m
    for (int i = 0; i < 3; i++) ext = SDL_max(ext, m->hi[i] - m->lo[i]);
    s = ext > 0 ? 2 / ext : 1;
    for (int i = 0; i < 3; i++) { p[i] = -(m->lo[i] + m->hi[i]) / 2 * s; world_set(pv, pv_model, k.transform3d, i, &p[i]); }
    world_set(pv, pv_model, k.transform3d, 6, &s);
    int ka = world_kind(pv, "animator", true);
    if (m->anim) {                        // (its pose: the clip, t)
        char an[200];
        const char *cn = clip >= 0 && m->anim && clip < m->anim->nclips ? m->anim->clips[clip].name : "";
        char esc[140] = "";
        for (size_t i = 0, o = 0; cn[i] && o + 2 < sizeof esc; i++) { if (cn[i] == '"' || cn[i] == '\\') esc[o++] = '\\'; esc[o++] = cn[i]; esc[o] = 0; }
        SDL_snprintf(an, sizeof an, "{ clip: \"%s\", t: %.6f, loop: true }", esc, t);
        char err[128];
        value v;
        if (value_parse(an, &v, err, sizeof err)) {
            if (!world_has(pv, pv_model, ka)) world_add(pv, pv_model, ka);
            world_set_value(pv, pv_model, ka, &v);
            value_free(&v);
        }
    } else if (world_has(pv, pv_model, ka)) world_detach(pv, pv_model, ka);
    float yr = yaw * SDL_PI_F / 180, pr = pitch * SDL_PI_F / 180, d = 3.4f * (zoom > 0.05f ? zoom : 0.05f);
    cam3d c;
    if (!draw3d_camera(pv, pv_cam, (float)w, (float)h, &c)) return 0;
    c.w = (float)w; c.h = (float)h;
    float eye[3] = { SDL_sinf(yr) * SDL_cosf(pr) * d, SDL_sinf(pr) * d, SDL_cosf(yr) * SDL_cosf(pr) * d }, at[3] = { 0, 0, 0 };
    draw3d_look(&c, eye, at);
    c.proj = m4_perspective(40, (float)w / (float)h, 0.05f, 100);
    c.vp = m4_mul(c.proj, c.view);
    draw3d_debug(false);
    rd_image img = draw3d_render(g_as, pv, pv_cam, &c, w, h, NODE_NONE);
    draw3d_debug(true);
    if (!img.id) return 0;
    if (m->anim && m->anim->njoints) {   // (its joints on the picture: plugins draw the bones)
        mesh_pose_in in;
        float ms[256];
        if (draw3d_pose_of(pv, pv_model, m, &in, ms)) {
            int nj = m->anim->njoints < 256 ? m->anim->njoints : 256;
            float *G = malloc(sizeof(float) * 16 * (size_t)m->anim->njoints);
            mat4 mm = m4_identity();
            draw3d_matrix(pv, pv_cam, pv_model, &mm);
            in.morphs = NULL;
            if (G && mesh_joints(m, &in, G)) {
                for (int j = 0; j < nj; j++) {
                    vec3 q = m4_point(mm, v3(G[j * 16 + 12], G[j * 16 + 13], G[j * 16 + 14]));
                    float x = c.vp.m[0] * q.x + c.vp.m[4] * q.y + c.vp.m[8] * q.z + c.vp.m[12], y = c.vp.m[1] * q.x + c.vp.m[5] * q.y + c.vp.m[9] * q.z + c.vp.m[13];
                    float ww = c.vp.m[3] * q.x + c.vp.m[7] * q.y + c.vp.m[11] * q.z + c.vp.m[15];
                    if (ww <= 1e-6f) ww = 1e-6f;
                    pv_joints[j * 2] = 0.5f + x / ww / 2; pv_joints[j * 2 + 1] = 0.5f - y / ww / 2;
                    pv_parent[j] = m->anim->joints[j].parent;
                }
                pv_nj = nj;
            }
            free(G);
        }
    }
    rd_target tg = assets_target(g_as, draw3d_target_key(pv, pv_cam), w, h);
    pv_last = tg;
    return tg.id != 0;
}
// the same, for ui2d (a tab on ux): the picture as ui2d's texture (0: none)
static unsigned long long ed_model_image(const char *path, int w, int h, float yaw, float pitch, float zoom, int clip, double t, int flags) {
    pv_last = (rd_target){ 0 };
    if (!ed_model(path, w, h, yaw, pitch, zoom, clip, t, flags) || !pv_last.id) return 0;
    return RD_TARGET_IMAGE(pv_last).id;
}
// pictures for ui2d (a tab on ux): a file's (PNG, JPEG, BMP, TGA, GIF), or made from RGBA; freed by the plugin
static unsigned long long ed_image_load(const char *path, int *w, int *h) {
    int iw = 0, ih = 0;
    unsigned char *px = image_read(path, &iw, &ih);
    if (!px || !g_rd) { if (px) image_release(px); return 0; }
    rd_image im = g_rd->image(g_rd, (rd_image){ 0 }, iw, ih, px);
    image_release(px);
    if (w) *w = iw;
    if (h) *h = ih;
    return im.id;
}
static unsigned long long ed_image_create(int w, int h, const void *rgba) {
    if (!g_rd || w < 1 || h < 1 || !rgba) return 0;
    return g_rd->image(g_rd, (rd_image){ 0 }, w, h, rgba).id;
}
static unsigned long long ed_image_update(unsigned long long id, int w, int h, const void *rgba) {   // (its pixels anew: the same id, or a new one at a new size)
    if (!g_rd || w < 1 || h < 1 || !rgba) return id;
    return g_rd->image(g_rd, (rd_image){ (uint32_t)id }, w, h, rgba).id;
}
static void ed_image_free(unsigned long long id) { if (g_rd && id && !(id & 0x80000000u)) g_rd->image_free(g_rd, (rd_image){ (uint32_t)id }); }
// the last preview's joints: up to max, on its picture (x, y: 0..1 across, down), their parents (-1: a root)
static int ed_model_joints(float *xy, int *parent, int max) {
    int n = pv_nj < max ? pv_nj : max;
    if (xy) memcpy(xy, pv_joints, sizeof(float) * 2 * (size_t)(n > 0 ? n : 0));
    if (parent) memcpy(parent, pv_parent, sizeof(int) * (size_t)(n > 0 ? n : 0));
    return n;
}

// what a plugin sees: our icons (UX_ICON_*: editor/ux/ux_icons.h, as #defines), the particles (editor/engine/particles.h),
// the editor's functions and our widgets' (ux)
#define X(n, str) "#define UX_ICON_" #n " " #str "\n"
static const char PLUGIN_ICONS[] = UX_ICONS_EACH(X);
#undef X

static const char *const DECLS =
    "typedef struct fx_def { float rate, duration, radius, width, height, angle, spread, drag, size_var;\n"
    "    int burst, max, shape, blend; _Bool loop, square;\n"
    "    float life[2], speed[2], gravity[2], spin[2], size[2]; unsigned char color[2][4]; } fx_def;\n"
    "typedef struct fx_particle { float x, y, vx, vy, age, life, k, rot, spin; } fx_particle;\n"
    "typedef struct fx { fx_def def; fx_particle *ps; int n, cap; double t, acc; int cycle; float x, y; unsigned int rng; int spawned; } fx;\n"
    "typedef struct fx_look_t { float x, y, size, rot; unsigned char rgba[4]; } fx_look_t;\n"
    "enum { FX_POINT, FX_CIRCLE, FX_BOX };\n"
    "enum { FX_ALPHA, FX_ADD };\n"
    "typedef struct sfxr_params { int wave; double env_attack, env_sustain, env_punch, env_decay;\n"
    "    double base_freq, freq_limit, freq_ramp, freq_dramp; double vib_strength, vib_speed, vib_delay;\n"
    "    double arp_mod, arp_speed; double duty, duty_ramp; double repeat_speed; double pha_offset, pha_ramp;\n"
    "    double lpf_freq, lpf_ramp, lpf_resonance; double hpf_freq, hpf_ramp; double volume; _Bool filter_on; } sfxr_params;\n"
    "typedef struct sfxr_param_info { const char *name, *label; double min, max; const char *group; int offset; } sfxr_param_info;\n"
    "enum { SFXR_RATE = 44100 };\n"
    "enum { ATLAS_SOURCES = 32, ATLAS_EXCLUDE = 256 };\n"
    "typedef struct atlas_frame { char name[128]; int x, y, w, h; } atlas_frame;\n"
    "typedef struct atlas_def { char sources[32][256]; int nsources; char exclude[256][256]; int nexclude;\n"
    "    int padding, max_size; _Bool power_of_two; char cut[256]; char image[512]; int w, h;\n"
    "    atlas_frame *frames; int nframes; char comment[1024]; } atlas_def;\n"
    "enum { TMAP_MAX = 512, TMAP_LAYERS = 16, TMAP_AUTOS = 8, TMAP_NONE = -1, TMAP_OUT = -2 };\n"
    "typedef struct tmap_decal { int tile; char image[128]; float x, y, deg, scale; _Bool flip; } tmap_decal;\n"
    "typedef struct tmap_layer { char name[64]; _Bool visible; int z; _Bool has_z; int *cells; _Bool decals; tmap_decal *d; int nd; } tmap_layer;\n"
    "typedef struct tmap_shape { char name[64]; double x, y, w, h; double *pts; int n; _Bool closed; char props[256]; } tmap_shape;\n"
    "typedef struct tmap_auto { char key[32]; int first, n; } tmap_auto;\n"
    "typedef struct tmap { char tileset[512]; int tile, w, h; tmap_layer layers[16]; int nlayers; tmap_auto autos[8]; int nautos; tmap_shape *areas, *paths; int nareas, npaths; char comment[512]; } tmap;\n"
    "typedef struct tmap_stamp { int w, h; int cells[4096]; } tmap_stamp;\n"
    "typedef enum { V_NULL, V_BOOL, V_NUM, V_STR, V_LIST, V_OBJ } value_kind;\n"
    "typedef struct value value;\n"
    "enum { FLOCK_NONE, FLOCK_BOUNCE, FLOCK_WRAP };\n"
    "typedef struct flock_def { int count, edges; double radius, separation, separation_radius, alignment, cohesion, goal, wander, avoid,\n"
    "    flee, flee_radius, leader; double min_speed, max_speed, max_force, size, field_w, field_h; unsigned char color[4], color2[4]; } flock_def;\n"
    "typedef struct flock { double *b; int n; double t, seed; } flock;\n"
    "enum { LAND_MAX_CELLS = 256 };\n"
    "enum { LAND_FLAT, LAND_HILLS };\n"
    "enum { LAND_SCULPT = 1, LAND_SMOOTH, LAND_FLATTEN, LAND_ERASE };\n"
    "typedef struct land_settings { double w, d; int cells; int kind, seed, octaves; double height, scale, ridges, sea;\n"
    "    unsigned char low[3], high[3], rock[3], snow[3]; double rock_slope, snow_at; } land_settings;\n"
    "typedef struct land land;\n"
    "enum { FOL_LAYERS = 16, FOL_MAX = 50000, FOL_MASK = 32, FOL_PARTS = 32 };\n"
    "enum { FOL_GRASS, FOL_FLOWERS, FOL_BUSHES, FOL_ROCKS, FOL_TREES, FOL_PINES, FOL_KINDS };\n"
    "enum { FOL_MEADOW, FOL_FOREST, FOL_ROCKY, FOL_SAMPLES };\n"
    "typedef struct fol_layer { char name[64], mesh[256]; double size[3], density, scale[2]; _Bool yaw;\n"
    "    double tilt, sink, color[3], shade, cluster, clump, spacing; int max; double wind, fade; int variants;\n"
    "    double align, slope[2]; _Bool has_alt; double alt[2]; int mn; char *mask; int npts; double *pts; } fol_layer;\n"
    "typedef struct fol_settings { int seed; double w, d, y; char ground[256]; int nlayers; fol_layer layers[16]; } fol_settings;\n"
    "typedef struct fol_items fol_items;\n"
    "typedef struct flock_opts { _Bool goal, leader; double gx, gy, lx, ly; const double *predators; int np; const double *obstacles; int no; } flock_opts;\n"
    "enum { SG_RATE = 44100, SG_NODES = 256, SG_LINKS = 512, SG_PARAMS = 6, SG_INS = 3 };\n"
    "typedef struct sg_param { const char *name; double min, max, def; const char *unit; int options; const char *const *names;\n"
    "    _Bool log, integer, file; } sg_param;\n"
    "typedef struct sg_pin { const char *name; _Bool control; double def; } sg_pin;\n"
    "typedef struct sg_kind { const char *name, *title, *about; unsigned color; int nin; sg_pin in[3]; _Bool has_out, out_control;\n"
    "    int nparam; sg_param p[6]; } sg_kind;\n"
    "typedef struct sg_node { int id, kind; float x, y; double p[6]; char file[256]; } sg_node;\n"
    "typedef struct sg_link { int from, to; char out[16], input[16]; } sg_link;\n"
    "typedef struct sg_graph { sg_node nodes[256]; int nnodes; sg_link links[512]; int nlinks; } sg_graph;\n"
    "typedef struct sg_info { double peak; int clipped, nodes; char err[128]; } sg_info;\n"
    "enum { BUL_PATTERNS = 64, BUL_ENEMIES = 32, BUL_WAVES = 64, BUL_PHASES = 8, BUL_PHASE_PATTERNS = 4 };\n"
    "enum { BUL_RING, BUL_FAN, BUL_RANDOM }; enum { BUL_DOT, BUL_SPARK, BUL_SHOT };\n"
    "enum { BUL_DOWN, BUL_SINE, BUL_DIVE, BUL_ZIGZAG, BUL_SWEEP, BUL_ARC }; enum { BUL_WAVES_MODE, BUL_BOSS_MODE, BUL_DONE_MODE };\n"
    "typedef struct bul_pattern { char name[32]; int kind, count, sprite; double spread, angle, spin, rate, volleys, delay, speed, accel,\n"
    "    curve, life, size; _Bool aim; char color[8]; double split_at; char split_pattern[32]; } bul_pattern;\n"
    "typedef struct bul_enemy { char name[32]; double hp, score, size, speed; char pattern[32]; } bul_enemy;\n"
    "typedef struct bul_wave { double at, gap, x, y, spacing; int count, path; _Bool has_y, mirror; char enemy[32], pattern[32]; } bul_wave;\n"
    "typedef struct bul_phase { double hp; char patterns[4][32]; int n; } bul_phase;\n"
    "typedef struct bul_def { bul_pattern patterns[64]; int npatterns; bul_enemy enemies[32]; int nenemies; bul_wave waves[64]; int nwaves;\n"
    "    _Bool has_boss; double boss_hp, boss_size, boss_score; bul_phase phases[8]; int nphases; _Bool has_field; double field_w, field_h; } bul_def;\n"
    "typedef struct bul_emitter { int pat; double x, y, t; int fired; int owner; } bul_emitter;\n"
    "typedef struct bul_bullet { double x, y, a, v, age, fade; int pat; } bul_bullet;\n"
    "typedef struct bul_state { double t; long long seed; bul_emitter *em; int nem, capem; bul_bullet *b; int nb, capb; } bul_state;\n"
    "typedef struct bul_ship { int id, kind, path; double x0, y0, x, y, t, hp, size, speed, hit; _Bool has_y0; } bul_ship;\n"
    "typedef struct bul_stage { double t; bul_state bul; bul_ship *ships; int nships, capships, next_id, mode, wave; _Bool has_boss;\n"
    "    double bx, by, bhp, bmax, bsize, bt, sway, bhit; int phase; _Bool in_; } bul_stage;\n"
    "typedef struct ui2d_vec2 { float x, y; } ui2d_vec2;\n"
    "typedef struct ui2d_rect { float x, y, w, h; } ui2d_rect;\n"
    "typedef struct ui2d_color { unsigned char r, g, b, a; } ui2d_color;\n"
    "typedef struct ui2d_glyph { float x0, y0, x1, y1, u0, v0, u1, v1, advance; } ui2d_glyph;\n"
    "typedef struct ui2d_font { void *user; unsigned long long texture; float px, ascent, line; _Bool (*glyph)(void *, unsigned, ui2d_glyph *); } ui2d_font;\n"
    "typedef struct ui2d_input { float mouse_x, mouse_y; _Bool mouse_in; _Bool down[3]; float wheel_x, wheel_y; double time; } ui2d_input;\n"
    "typedef struct ui2d_stats { int submitted, culled, cut, skipped, vertices, commands; } ui2d_stats;\n"
    "typedef struct ui2d_item { _Bool hovered, pressed, clicked, double_clicked, released, dragging; int button; ui2d_vec2 mouse, drag; } ui2d_item;\n"
    "typedef struct ui2d_ctx ui2d_ctx;\n"
    "typedef struct ui2d_graph ui2d_graph;\n"
    "typedef struct ui2d_graph_view { float x, y, zoom; } ui2d_graph_view;\n"
    "typedef struct ui2d_graph_style { ui2d_color background, grid, grid_major, node, node_edge, header, title, text, dim, selected, hovered, box, wire_hover;\n"
    "    ui2d_color types[8]; float header_h, row_h, pad, pin_r, wire, text_size, grid_step, round; _Bool minimap; float flow; double time; } ui2d_graph_style;\n"
    "typedef struct ui2d_graph_stats { int nodes, nodes_drawn, links, links_drawn; } ui2d_graph_stats;\n"
    "enum { CG_FILE, CG_FUNC, CG_STMT, CG_DECL, CG_CALL, CG_IF, CG_LOOP, CG_SWITCH, CG_CASE, CG_RETURN, CG_JUMP, CG_LABEL, CG_DIRECTIVE, CG_GLOBAL, CG_EXPR, CG_KINDS };\n"
    "enum { CG_NEXT, CG_THEN, CG_ELSE, CG_BODY };\n"
    "enum { CG_PINS = 24, CG_LINES = 5, CG_CHIP_READS = 4, CG_CHIP_LINES = 40 };\n"
    "typedef struct cg_node { int kind, frame; int line, end_line, pos, end; int full_end; int prev, next; char title[48]; char text[5][64]; int ntext; int nports, port[3];\n"
    "    _Bool flow_in, flow_out; char outs[24][32]; int nouts; char ins[24][32]; int nins; float x, y, w, h;\n"
    "    float dx, dy, alpha; unsigned color; char via[160]; int tag_pos, tag_end; int tags_pos; int parent, slot; int floating; } cg_node;\n"
    "typedef struct cg_edge { int from, port, to; _Bool back; } cg_edge;\n"
    "typedef struct cg_link { int from, out, to, in; } cg_link;\n"
    "typedef struct cg_frame { char title[96]; float x, y, w, h; int head; float dx, dy; int tag_pos, tag_end; int body; } cg_frame;\n"
    "typedef struct cg_comment { int frame; float x, y, w, h, dx, dy; char title[64]; unsigned color; int tag_pos, tag_end; } cg_comment;\n"
    "enum { CGV_NUM, CGV_BOOL, CGV_TEXT };\n"
    "typedef struct cg_value { int kind, pos, end, row, col, ncol; } cg_value;\n"
    "typedef struct cg_field { char name[48]; int pos, end; _Bool alone; } cg_field;\n"
    "typedef struct cg_tie { int frame; char id[16]; float x, y, dx, dy; int tag_pos, tag_end; } cg_tie;\n"
    "typedef struct cg_float { int frame; int pos, end; int head_end; int inner, inner_end; float dx, dy, x, y, w, h; int first; } cg_float;\n"
    "typedef struct cg_metrics { float header_h, row_h, pad, char_w, title_char_w, gap_x, gap_y, min_w, max_w, wrap_w; } cg_metrics;\n"
    "typedef struct cg_graph { cg_node *nodes; int nnodes, capnodes; cg_edge *edges; int nedges, capedges; cg_link *links; int nlinks, caplinks;\n"
    "    cg_frame *frames; int nframes, capframes; cg_comment *comments; int ncomments, capcomments; cg_tie *ties; int nties, capties; cg_float *floats; int nfloats, capfloats;\n"
    "    int functions, statements; float w, h; char err[160]; } cg_graph;\n"
    "typedef struct opt_menu opt_menu;\n"
    "typedef struct opt_event { int kind; char id[32]; } opt_event;\n"
    "enum { OPT_EV_APPLY, OPT_EV_CHANGE, OPT_EV_BUTTON, OPT_EV_RESET, OPT_EV_DISCARD, OPT_EV_OPEN, OPT_EV_CLOSE };\n"
    "struct value { value_kind kind; _Bool b; double n; char *s; int count, cap; value *items; char **keys; };\n"
    // ux (editor/ux): our widgets, a plugin's tab_ux(ux *x, void *doc, ui2d_rect area) on them
    "typedef struct ux ux;\n"
    "typedef enum ux_face { UX_REGULAR, UX_MEDIUM, UX_HEAD, UX_MONO, UX_ICONS, UX_FACES } ux_face;\n"
    "typedef enum ux_token { UX_BG, UX_SURFACE, UX_RAISED, UX_FIELD, UX_TEXT, UX_TEXT2, UX_TEXT3, UX_BORDER, UX_BORDER_SUBTLE,\n"
    "    UX_ACCENT, UX_ACCENT_SUBTLE, UX_ACCENT_FG, UX_SUCCESS, UX_WARNING, UX_DANGER, UX_HOVER, UX_ACTIVE, UX_FOCUS,\n"
    "    UX_AXIS_X, UX_AXIS_Y, UX_AXIS_Z, UX_DIRTY, UX_TOKENS } ux_token;\n"
    "typedef struct ux_theme { ui2d_color c[22]; float radius, row, gap, pad, text, text_sm, label, motion; } ux_theme;\n"
    "typedef struct ux_tab { const char *label, *icon, *tip; _Bool dirty, closable; const char *icon_tip; } ux_tab;\n"
    "enum { UX_LINE_ENTER = 1, UX_LINE_UP, UX_LINE_DOWN, UX_LINE_ESCAPE };\n"
    "enum { UX_CURSOR_DEFAULT, UX_CURSOR_HAND, UX_CURSOR_TEXT, UX_CURSOR_EW, UX_CURSOR_NS, UX_CURSOR_MOVE, UX_CURSOR_CROSS, UX_CURSOR_NO, UX_CURSOR_NWSE, UX_CURSOR_NESW };\n"
    "typedef struct ux_canvas_io { _Bool hovered, pressed, down, clicked, right_clicked, double_clicked; int button; ui2d_vec2 mouse, delta; float wheel; } ux_canvas_io;\n"
    // ux_code (editor/ux/ux_code.h): the code editor, in a plugin's tab too
    "typedef struct ux_code ux_code;\n"
    "typedef enum ux_code_mark_kind { UX_CODE_ERROR = 1, UX_CODE_STOP, UX_CODE_BREAK } ux_code_mark_kind;\n"
    "typedef struct ux_code_mark { int line, kind; } ux_code_mark;\n"
    "typedef struct ux_code_opts { const char *lang; _Bool read_only; const ux_code_mark *marks; int nmarks; int tab; float size; const char *placeholder; _Bool definitions; } ux_code_opts;\n"
    "typedef struct ux_code_result { _Bool changed, refused, focused; int caret, anchor; int line, column, lines; int toggle_line; int definition; _Bool f9; } ux_code_result;\n"
    "typedef struct review_status { _Bool sig_ok, accepted, rejected, mine, can_review, from_here; int accepts, rejects; } review_status;\n";
static const struct { const char *decl; void *fn; } FUNCS[] = {
    { "void fx_defaults(fx_def *d);", (void *)fx_defaults },
    { "void fx_check(fx_def *d);", (void *)fx_check },
    { "_Bool fx_preset(fx_def *d, const char *name);", (void *)fx_preset },
    { "const char *fx_preset_name(int i);", (void *)fx_preset_name },
    { "_Bool fx_load(fx_def *d, const char *path, char *err, int errcap);", (void *)fx_load },
    { "_Bool fx_parse(fx_def *d, const char *json5, char *err, int errcap);", (void *)fx_parse },
    { "_Bool fx_save(const fx_def *d, const char *path);", (void *)fx_save },
    { "void fx_init(fx *e, const fx_def *d, unsigned int seed);", (void *)fx_init },
    { "void fx_set(fx *e, const fx_def *d);", (void *)fx_set },
    { "void fx_free(fx *e);", (void *)fx_free },
    { "void fx_step(fx *e, float dt);", (void *)fx_step },
    { "void fx_look(const fx *e, int i, fx_look_t *out);", (void *)fx_look },
    { "const sfxr_param_info *sfxr_param(int i);", (void *)sfxr_param },
    { "const char *sfxr_wave_name(int wave);", (void *)sfxr_wave_name },
    { "void sfxr_defaults(sfxr_params *p);", (void *)sfxr_defaults },
    { "void sfxr_check(sfxr_params *p);", (void *)sfxr_check },
    { "_Bool sfxr_preset(sfxr_params *p, const char *kind, unsigned seed);", (void *)sfxr_preset },
    { "const char *sfxr_preset_kind(int i);", (void *)sfxr_preset_kind },
    { "const char *sfxr_preset_label(int i);", (void *)sfxr_preset_label },
    { "void sfxr_randomize(sfxr_params *p, unsigned seed);", (void *)sfxr_randomize },
    { "void sfxr_mutate(sfxr_params *p, unsigned seed);", (void *)sfxr_mutate },
    { "_Bool sfxr_parse(sfxr_params *p, const char *json5, char *err, int errcap);", (void *)sfxr_parse },
    { "_Bool sfxr_load(sfxr_params *p, const char *path, char *err, int errcap);", (void *)sfxr_load },
    { "_Bool sfxr_save(const sfxr_params *p, const char *path);", (void *)sfxr_save },
    { "int sfxr_render(const sfxr_params *p, unsigned noise_seed, double gain, float **out);", (void *)sfxr_render },
    { "_Bool sfxr_save_wav(const float *s, int n, const char *path);", (void *)sfxr_save_wav },
    { "int audio_samples(const float *mono, int n, int rate, float volume, float pan, float pitch);", (void *)audio_samples },
    { "_Bool audio_playing(int handle);", (void *)audio_playing },
    { "void audio_stop(int handle);", (void *)audio_stop },
    { "_Bool audio_ready(void);", (void *)audio_ready },
    { "void atlas_defaults(atlas_def *d);", (void *)atlas_defaults },
    { "_Bool atlas_load(atlas_def *d, const char *path, char *err, int errcap);", (void *)atlas_load },
    { "_Bool atlas_save(const atlas_def *d, const char *path);", (void *)atlas_save },
    { "void atlas_free(atlas_def *d);", (void *)atlas_free },
    { "_Bool atlas_is_cut(const atlas_def *d);", (void *)atlas_is_cut },
    { "int atlas_pack(atlas_def *d, const char *atlas_path, unsigned char **rgba, char *err, int errcap);", (void *)atlas_pack },
    { "int atlas_list(const atlas_def *d, const char *atlas_path, char (**out)[256], _Bool **excluded);", (void *)atlas_list },
    { "double atlas_sources_time(const atlas_def *d, const char *atlas_path);", (void *)atlas_sources_time },
    { "_Bool atlas_write_png(const unsigned char *rgba, int w, int h, const char *path);", (void *)atlas_write_png },
    { "int atlas_segments(atlas_def *d, const char *atlas_path, char *err, int errcap);", (void *)atlas_segments },
    { "void atlas_world_file(const char *atlas_path, const char *world_path, char *out, int cap);", (void *)atlas_world_file },
    { "int atlas_pack_all(const char *world_dir);", (void *)atlas_pack_all },
    { "void atlas_add_frame(atlas_def *d, const char *name, int x, int y, int w, int h);", (void *)atlas_add_frame },
    { "void atlas_remove_frame(atlas_def *d, int i);", (void *)atlas_remove_frame },
    { "void flock_defaults(flock_def *d);", (void *)flock_defaults },
    { "void flock_check(flock_def *d);", (void *)flock_check },
    { "_Bool flock_preset(flock_def *d, const char *name);", (void *)flock_preset },
    { "const char *flock_preset_name(int i);", (void *)flock_preset_name },
    { "const char *flock_preset_label(int i);", (void *)flock_preset_label },
    { "_Bool flock_parse(flock_def *d, const char *json5, char *err, int errcap);", (void *)flock_parse },
    { "_Bool flock_load(flock_def *d, const char *path, char *err, int errcap);", (void *)flock_load },
    { "_Bool flock_save(const flock_def *d, const char *path);", (void *)flock_save },
    { "void flock_init(flock *f, const flock_def *d, int seed, int count);", (void *)flock_init },
    { "void flock_resize(flock *f, const flock_def *d, int count);", (void *)flock_resize },
    { "void flock_free(flock *f);", (void *)flock_free },
    { "void flock_step(flock *f, const flock_def *d, double dt, const flock_opts *opts);", (void *)flock_step },
    { "void flock_look(const flock *f, const flock_def *d, int i, float *tri, unsigned char *rgba);", (void *)flock_look },
    { "int sg_kinds(void);", (void *)sg_kinds },
    { "const sg_kind *sg_kind_at(int i);", (void *)sg_kind_at },
    { "int sg_kind_of(const char *name);", (void *)sg_kind_of },
    { "void sg_defaults(sg_node *n);", (void *)sg_defaults },
    { "void sg_check(sg_node *n);", (void *)sg_check },
    { "_Bool sg_parse(sg_graph *g, const char *json5, char *err, int errcap);", (void *)sg_parse },
    { "_Bool sg_load(sg_graph *g, const char *path, char *err, int errcap);", (void *)sg_load },
    { "char *sg_write(const sg_graph *g);", (void *)sg_write },
    { "_Bool sg_save(const sg_graph *g, const char *path);", (void *)sg_save },
    { "int sg_render(const sg_graph *g, const char *dir, float **out, sg_info *info);", (void *)sg_render },
    { "_Bool sg_write_wav(const float *s, int n, const char *path);", (void *)sg_write_wav },
    { "void bul_pattern_defaults(bul_pattern *p);", (void *)bul_pattern_defaults },
    { "_Bool bul_parse(bul_def *d, const char *json5, char *err, int errcap);", (void *)bul_parse },
    { "_Bool bul_load(bul_def *d, const char *path, char *err, int errcap);", (void *)bul_load },
    { "char *bul_write(const bul_def *d);", (void *)bul_write },
    { "_Bool bul_save(const bul_def *d, const char *path);", (void *)bul_save },
    { "int bul_pattern_of(const bul_def *d, const char *name);", (void *)bul_pattern_of },
    { "int bul_enemy_of(const bul_def *d, const char *name);", (void *)bul_enemy_of },
    { "unsigned bul_rgb(const char *color);", (void *)bul_rgb },
    { "void bul_field(const bul_def *d, double *w, double *h);", (void *)bul_field },
    { "void bul_new(bul_state *st, long long seed);", (void *)bul_new },
    { "void bul_free(bul_state *st);", (void *)bul_free },
    { "void bul_emit(bul_state *st, int pattern, double x, double y, int owner);", (void *)bul_emit },
    { "void bul_stop(bul_state *st, int owner);", (void *)bul_stop },
    { "void bul_step(const bul_def *d, bul_state *st, double dt, double tx, double ty);", (void *)bul_step },
    { "double bul_alpha(const bul_bullet *b);", (void *)bul_alpha },
    { "void bul_stage_new(const bul_def *d, bul_stage *sg, long long seed);", (void *)bul_stage_new },
    { "void bul_stage_free(bul_stage *sg);", (void *)bul_stage_free },
    { "int bul_stage_step(const bul_def *d, bul_stage *sg, double dt, double tx, double ty);", (void *)bul_stage_step },
    { "ux_theme *ux_get_theme(ux *x);", (void *)ux_get_theme },
    { "ui2d_ctx *ux_ui2d(ux *x);", (void *)ux_ui2d },
    { "float ux_dt(const ux *x);", (void *)ux_dt },
    { "void ux_push_id(ux *x, const char *s);", (void *)ux_push_id },
    { "void ux_push_idi(ux *x, int i);", (void *)ux_push_idi },
    { "void ux_pop_id(ux *x);", (void *)ux_pop_id },
    { "_Bool ux_link(ux *x, ui2d_rect r, const char *id, const char *label);", (void *)ux_link },
    { "unsigned long long ux_id(ux *x, const char *s);", (void *)ux_id },
    { "ui2d_rect ux_row(ux *x, float h);", (void *)ux_row },
    { "void ux_space(ux *x, float h);", (void *)ux_space },
    { "void ux_indent(ux *x, float dx);", (void *)ux_indent },
    { "void ux_column_begin(ux *x, ui2d_rect r);", (void *)ux_column_begin },
    { "float ux_column_end(ux *x);", (void *)ux_column_end },
    { "ui2d_rect ux_area(const ux *x);", (void *)ux_area },
    { "float ux_cursor(const ux *x);", (void *)ux_cursor },
    { "void ux_set_mouse_look(ux *x, int cursor);", (void *)ux_set_mouse_look },
    { "ui2d_rect ux_cut(ui2d_rect *r, int side, float size, float gap);", (void *)ux_cut },
    { "_Bool ux_click(ux *x, ui2d_rect r, const char *id, _Bool *hover);", (void *)ux_click },
    { "_Bool ux_mouse_down(const ux *x, int button);", (void *)ux_mouse_down },
    { "int ux_mods(const ux *x);", (void *)ux_mods },
    { "_Bool ux_segmented(ux *x, ui2d_rect r, const char *id, const char *const *items, int n, int *at);", (void *)ux_segmented },
    { "float ux_segmented_w(ux *x, const char *const *items, int n);", (void *)ux_segmented_w },
    { "_Bool ux_item(ux *x, const char *label, _Bool selected);", (void *)ux_item },
    { "_Bool ux_item_note(ux *x, const char *label, const char *note, _Bool selected);", (void *)ux_item_note },
    { "void ux_separator(ux *x);", (void *)ux_separator },
    { "void ux_paragraph(ux *x, const char *text, ux_face face, float size, ux_token color);", (void *)ux_paragraph },
    { "void ux_table_begin(ux *x, const char *id, ui2d_rect r, const char *const *titles, int ncols);", (void *)ux_table_begin },
    { "_Bool ux_table_row(ux *x, _Bool selected);", (void *)ux_table_row },
    { "void ux_table_cell(ux *x, const char *text, ui2d_color c);", (void *)ux_table_cell },
    { "void ux_table_reveal(ux *x, int row);", (void *)ux_table_reveal },
    { "void ux_table_end(ux *x);", (void *)ux_table_end },
    { "const char *ux_markdown(ux *x, const char *id, const char *text, float size);", (void *)ux_markdown },
    { "ux_code *ux_code_new(void);", (void *)ux_code_new },
    { "void ux_code_free(ux_code *c);", (void *)ux_code_free },
    { "ux_code_result ux_code_show(ux *x, ux_code *c, ui2d_rect r, char *buf, int cap, const ux_code_opts *o);", (void *)ux_code_show },
    { "void ux_code_goto(ux_code *c, int line, int column);", (void *)ux_code_goto },
    { "void ux_code_forget(ux_code *c);", (void *)ux_code_forget },
    { "ui2d_vec2 ux_mouse(const ux *x);", (void *)ux_mouse },
    { "_Bool ux_mouse_over(ux *x, ui2d_rect r);", (void *)ux_mouse_over },
    { "_Bool ux_key(ux *x, unsigned int key, _Bool ctrl);", (void *)ux_key },
    { "_Bool ux_wants_keyboard(const ux *x);", (void *)ux_wants_keyboard },
    { "void ux_scroll_begin(ux *x, const char *id, ui2d_rect area);", (void *)ux_scroll_begin },
    { "void ux_scroll_end(ux *x);", (void *)ux_scroll_end },
    { "float ux_scroll_get(ux *x, const char *id, float *most);", (void *)ux_scroll_get },
    { "void ux_scroll_set(ux *x, const char *id, float y, _Bool now);", (void *)ux_scroll_set },
    { "void ux_text(ux *x, const char *text, ux_face face, float size, ux_token color);", (void *)ux_text },
    { "void ux_text_in(ux *x, ui2d_rect r, const char *text, ux_face face, float size, ui2d_color c, int align);", (void *)ux_text_in },
    { "float ux_text_w(ux *x, ux_face face, float size, const char *text);", (void *)ux_text_w },
    { "void ux_text_num(ux *x, ui2d_rect r, const char *text, ux_face face, float size, ui2d_color c, int align);", (void *)ux_text_num },
    { "float ux_text_num_w(ux *x, ux_face face, float size, const char *text);", (void *)ux_text_num_w },
    { "const ui2d_font *ux_face_font(ux *x, ux_face face, float size);", (void *)ux_face_font },
    { "_Bool ux_button(ux *x, const char *label);", (void *)ux_button },
    { "_Bool ux_icon_button(ux *x, ui2d_rect r, const char *id, const char *icon, ux_token color);", (void *)ux_icon_button },
    { "_Bool ux_button_in(ux *x, ui2d_rect r, const char *id, const char *icon, const char *label, ux_token tint, _Bool primary, _Bool enabled);", (void *)ux_button_in },
    { "float ux_button_w(ux *x, const char *icon, const char *label);", (void *)ux_button_w },
    { "void ux_tip(ux *x, ui2d_rect r, const char *id, const char *text);", (void *)ux_tip },
    { "void ux_code_tip(ux *x, ui2d_rect r, const char *id, const char *text);", (void *)ux_code_tip },
    { "_Bool ux_group_begin(ux *x, const char *title, _Bool *open);", (void *)ux_group_begin },
    { "void ux_group_end(ux *x);", (void *)ux_group_end },
    { "_Bool ux_prop_float(ux *x, const char *label, float *v);", (void *)ux_prop_float },
    { "_Bool ux_prop_range(ux *x, const char *label, float *v, float lo, float hi);", (void *)ux_prop_range },
    { "_Bool ux_prop_int(ux *x, const char *label, int *v);", (void *)ux_prop_int },
    { "_Bool ux_prop_bool(ux *x, const char *label, _Bool *v);", (void *)ux_prop_bool },
    { "void ux_prop_tip(ux *x, const char *tip);", (void *)ux_prop_tip },
    { "_Bool ux_prop_tool(ux *x, const char *icon, const char *tip);", (void *)ux_prop_tool },
    { "ui2d_rect ux_prop_field(ux *x, const char *label);", (void *)ux_prop_field },
    { "_Bool ux_prop_text(ux *x, const char *label, char *buf, int cap);", (void *)ux_prop_text },
    { "_Bool ux_prop_color(ux *x, const char *label, unsigned char rgba[4]);", (void *)ux_prop_color },
    { "_Bool ux_prop_slider(ux *x, const char *label, float *v, float lo, float hi, float step);", (void *)ux_prop_slider },
    { "_Bool ux_prop_switch(ux *x, const char *label, _Bool *v);", (void *)ux_prop_switch },
    { "_Bool ux_switch_in(ux *x, ui2d_rect r, const char *id, _Bool *v);", (void *)ux_switch_in },
    { "_Bool ux_radio(ux *x, const char *id, const char *const *items, int n, int *at);", (void *)ux_radio },
    { "void ux_progress(ux *x, ui2d_rect r, float k, const char *text);", (void *)ux_progress },
    { "void ux_progress_ex(ux *x, ui2d_rect r, float k, const char *text, float radius);", (void *)ux_progress_ex },
    { "void ux_spinner(ux *x, ui2d_vec2 c, float radius);", (void *)ux_spinner },
    { "void ux_toast(ux *x, const char *text, const char *icon, int tone);", (void *)ux_toast },
    { "_Bool ux_eval(const char *text, double *out);", (void *)ux_eval },
    { "_Bool ux_prop_vec(ux *x, const char *label, float *v, int n);", (void *)ux_prop_vec },
    { "_Bool ux_prop_enum(ux *x, const char *label, const char *const *items, int n, int *at);", (void *)ux_prop_enum },
    { "void ux_prop_label(ux *x, const char *label, const char *value);", (void *)ux_prop_label },
    { "_Bool ux_slider(ux *x, const char *id, ui2d_rect r, float *v, float lo, float hi);", (void *)ux_slider },
    { "_Bool ux_input(ux *x, const char *id, ui2d_rect r, char *buf, int cap, const char *hint);", (void *)ux_input },
    { "int ux_line(ux *x, const char *id, ui2d_rect r, char *buf, int cap, const char *hint, const char *icon);", (void *)ux_line },
    { "void ux_focus(ux *x, const char *id, const char *text);", (void *)ux_focus },
    { "void ux_line_set(ux *x, const char *id, const char *text);", (void *)ux_line_set },
    { "void ux_edit_begin(ux *x, unsigned long long id, const char *text);", (void *)ux_edit_begin },
    { "void ux_edit_begin_all(ux *x, unsigned long long id, const char *text);", (void *)ux_edit_begin_all },
    { "int ux_edit_chord(ux *x);", (void *)ux_edit_chord },
    { "int ux_edit_enter_mods(ux *x);", (void *)ux_edit_enter_mods },
    { "int ux_edit_inline(ux *x, unsigned long long id, ui2d_rect r, char *buf, int cap);", (void *)ux_edit_inline },
    { "_Bool ux_editing(const ux *x, unsigned long long id);", (void *)ux_editing },
    { "int ux_tabs(ux *x, const char *id, ui2d_rect r, const ux_tab *tabs, int n, int at, int *close);", (void *)ux_tabs },
    { "_Bool ux_chip(ux *x, ui2d_rect r, const char *id, const char *icon, const char *label, _Bool on);", (void *)ux_chip },
    { "float ux_chip_w(ux *x, const char *icon, const char *label);", (void *)ux_chip_w },
    { "void ux_menu_open(ux *x, const char *id);", (void *)ux_menu_open },
    { "_Bool ux_context(ux *x, const char *id);", (void *)ux_context },
    { "_Bool ux_menu_begin(ux *x, const char *id);", (void *)ux_menu_begin },
    { "_Bool ux_menu_item(ux *x, const char *label, const char *icon);", (void *)ux_menu_item },
    { "_Bool ux_menu_item_ex(ux *x, const char *label, const char *icon, const char *shortcut, _Bool enabled, _Bool danger);", (void *)ux_menu_item_ex },
    { "void ux_menu_separator(ux *x);", (void *)ux_menu_separator },
    { "_Bool ux_menu_sub_begin(ux *x, const char *label);", (void *)ux_menu_sub_begin },
    { "void ux_menu_sub_end(ux *x);", (void *)ux_menu_sub_end },
    { "void ux_menu_end(ux *x);", (void *)ux_menu_end },
    { "void ux_menu_label(ux *x, const char *text);", (void *)ux_menu_label },
    { "void ux_menu_open_at(ux *x, const char *id, ui2d_vec2 at, float w);", (void *)ux_menu_open_at },
    { "_Bool ux_menu_swatch(ux *x, const char *label, ui2d_color c, const char *note, _Bool checked);", (void *)ux_menu_swatch },
    { "_Bool ux_menu_is_open(const ux *x, const char *id);", (void *)ux_menu_is_open },
    { "_Bool ux_menu_check(ux *x, const char *label, const char *icon, const char *shortcut, _Bool checked, _Bool enabled);", (void *)ux_menu_check },
    { "_Bool ux_prop_num(ux *x, const char *label, float *v, float lo, float hi, float step);", (void *)ux_prop_num },
    { "_Bool ux_prop_int_in(ux *x, const char *label, int *v, int lo, int hi);", (void *)ux_prop_int_in },
    { "_Bool ux_check(ux *x, ui2d_rect r, const char *id, const char *label, _Bool *v);", (void *)ux_check },
    { "float ux_check_w(ux *x, const char *label);", (void *)ux_check_w },
    { "_Bool ux_enum_in(ux *x, ui2d_rect r, const char *id, const char *const *items, int n, int *at);", (void *)ux_enum_in },
    { "ux_canvas_io ux_canvas(ux *x, ui2d_rect r, const char *id);", (void *)ux_canvas },
    { "void ed_code_goto(const char *path, int line);", (void *)ed_code_goto },
    { "const char *ed_code_file(void);", (void *)ed_code_file },
    { "_Bool ed_code_dirty(void);", (void *)ed_code_dirty },
    { "char *ed_code_text(const char *path, int *len);", (void *)ed_code_text },
    { "_Bool ed_code_set(const char *path, const char *text);", (void *)ed_code_set },
    { "int ed_code_version(const char *path);", (void *)ed_code_version },
    { "_Bool ed_code_unsaved(const char *path);", (void *)ed_code_unsaved },
    { "_Bool ed_code_save(const char *path);", (void *)ed_code_save },
    { "_Bool ed_break_toggle(const char *path, int line);", (void *)ed_break_toggle },
    { "_Bool ed_break_has(const char *path, int line);", (void *)ed_break_has },
    { "char *ed_kept(const char *what, const char *path);", (void *)ed_kept },
    { "void ed_keep(const char *what, const char *path, const char *text);", (void *)ed_keep },
    { "_Bool ed_stopped(const char *path, int *line);", (void *)ed_stopped },
    { "const ui2d_font *ed_view_font(int px);", (void *)ed_view_font },
    { "ui2d_stats ui2d_get_stats(const ui2d_ctx *u);", (void *)ui2d_get_stats },
    { "void ui2d_set_aa(ui2d_ctx *u, _Bool on);", (void *)ui2d_set_aa },
    { "void ui2d_push_transform(ui2d_ctx *u, float dx, float dy, float scale);", (void *)ui2d_push_transform },
    { "void ui2d_pop_transform(ui2d_ctx *u);", (void *)ui2d_pop_transform },
    { "ui2d_vec2 ui2d_to_view(const ui2d_ctx *u, ui2d_vec2 p);", (void *)ui2d_to_view },
    { "ui2d_vec2 ui2d_from_view(const ui2d_ctx *u, ui2d_vec2 p);", (void *)ui2d_from_view },
    { "float ui2d_scale(const ui2d_ctx *u);", (void *)ui2d_scale },
    { "_Bool ui2d_push_clip(ui2d_ctx *u, ui2d_rect r);", (void *)ui2d_push_clip },
    { "void ui2d_pop_clip(ui2d_ctx *u);", (void *)ui2d_pop_clip },
    { "_Bool ui2d_visible(ui2d_ctx *u, ui2d_rect r);", (void *)ui2d_visible },
    { "ui2d_rect ui2d_clip_rect(const ui2d_ctx *u);", (void *)ui2d_clip_rect },
    { "void ui2d_rect_fill(ui2d_ctx *u, ui2d_rect r, float radius, ui2d_color c);", (void *)ui2d_rect_fill },
    { "void ui2d_rect_fill_v(ui2d_ctx *u, ui2d_rect r, ui2d_color top, ui2d_color bottom);", (void *)ui2d_rect_fill_v },
    { "void ui2d_rect_stroke(ui2d_ctx *u, ui2d_rect r, float radius, float thickness, ui2d_color c);", (void *)ui2d_rect_stroke },
    { "void ui2d_line(ui2d_ctx *u, ui2d_vec2 a, ui2d_vec2 b, float thickness, ui2d_color c);", (void *)ui2d_line },
    { "void ui2d_polyline(ui2d_ctx *u, const ui2d_vec2 *p, int n, _Bool closed, float thickness, ui2d_color c);", (void *)ui2d_polyline },
    { "void ui2d_bezier(ui2d_ctx *u, ui2d_vec2 p0, ui2d_vec2 p1, ui2d_vec2 p2, ui2d_vec2 p3, float thickness, ui2d_color c);", (void *)ui2d_bezier },
    { "void ui2d_circle_fill(ui2d_ctx *u, ui2d_vec2 c, float r, ui2d_color col);", (void *)ui2d_circle_fill },
    { "void ui2d_circle_stroke(ui2d_ctx *u, ui2d_vec2 c, float r, float thickness, ui2d_color col);", (void *)ui2d_circle_stroke },
    { "void ui2d_triangle_fill(ui2d_ctx *u, ui2d_vec2 a, ui2d_vec2 b, ui2d_vec2 c, ui2d_color col);", (void *)ui2d_triangle_fill },
    { "void ui2d_convex_fill(ui2d_ctx *u, const ui2d_vec2 *p, int n, ui2d_color c);", (void *)ui2d_convex_fill },
    { "void ui2d_image_quad(ui2d_ctx *u, unsigned long long texture, const ui2d_vec2 p[4], ui2d_rect uv, ui2d_color tint);", (void *)ui2d_image_quad },
    { "void ui2d_image(ui2d_ctx *u, unsigned long long texture, ui2d_rect r, ui2d_rect uv, ui2d_color tint);", (void *)ui2d_image },
    { "float ui2d_text(ui2d_ctx *u, const ui2d_font *f, ui2d_vec2 pos, float size, ui2d_color c, const char *text, int len);", (void *)ui2d_text },
    { "ui2d_vec2 ui2d_text_size(const ui2d_font *f, float size, const char *text, int len);", (void *)ui2d_text_size },
    { "ui2d_item ui2d_interact(ui2d_ctx *u, unsigned long long id, ui2d_rect r);", (void *)ui2d_interact },
    { "unsigned long long ui2d_id(const char *s);", (void *)ui2d_id },
    { "unsigned long long ui2d_hot(const ui2d_ctx *u);", (void *)ui2d_hot },
    { "unsigned long long ui2d_active(const ui2d_ctx *u);", (void *)ui2d_active },
    { "ui2d_vec2 ui2d_mouse(const ui2d_ctx *u);", (void *)ui2d_mouse },
    { "const ui2d_input *ui2d_get_input(const ui2d_ctx *u);", (void *)ui2d_get_input },
    { "_Bool ui2d_mouse_pressed(const ui2d_ctx *u, int button);", (void *)ui2d_mouse_pressed },
    { "_Bool ui2d_mouse_released(const ui2d_ctx *u, int button);", (void *)ui2d_mouse_released },
    { "void ui2d_layer(ui2d_ctx *u, int n);", (void *)ui2d_layer },
    { "int ui2d_get_layer(const ui2d_ctx *u);", (void *)ui2d_get_layer },
    { "ui2d_graph *ui2d_graph_new(void);", (void *)ui2d_graph_new },
    { "void ui2d_graph_free(ui2d_graph *g);", (void *)ui2d_graph_free },
    { "void ui2d_graph_style_default(ui2d_graph_style *s);", (void *)ui2d_graph_style_default },
    { "void ui2d_graph_begin(ui2d_graph *g, ui2d_ctx *u, ui2d_rect area, ui2d_graph_view *view, const ui2d_font *font, const ui2d_graph_style *style);", (void *)ui2d_graph_begin },
    { "_Bool ui2d_graph_node_begin(ui2d_graph *g, unsigned long long id, float *x, float *y, const char *title, float width);", (void *)ui2d_graph_node_begin },
    { "void ui2d_graph_input(ui2d_graph *g, int pin, const char *name, int type);", (void *)ui2d_graph_input },
    { "void ui2d_graph_output(ui2d_graph *g, int pin, const char *name, int type);", (void *)ui2d_graph_output },
    { "void ui2d_graph_text(ui2d_graph *g, const char *text, ui2d_color c);", (void *)ui2d_graph_text },
    { "void ui2d_graph_node_end(ui2d_graph *g);", (void *)ui2d_graph_node_end },
    { "void ui2d_graph_link(ui2d_graph *g, int id, int from_pin, int to_pin);", (void *)ui2d_graph_link },
    { "void ui2d_graph_end(ui2d_graph *g);", (void *)ui2d_graph_end },
    { "_Bool ui2d_graph_link_created(ui2d_graph *g, int *from_pin, int *to_pin);", (void *)ui2d_graph_link_created },
    { "_Bool ui2d_graph_link_removed(ui2d_graph *g, int *link);", (void *)ui2d_graph_link_removed },
    { "_Bool ui2d_graph_node_deleted(ui2d_graph *g, unsigned long long *node);", (void *)ui2d_graph_node_deleted },
    { "_Bool ui2d_graph_context(ui2d_graph *g, ui2d_vec2 *at);", (void *)ui2d_graph_context },
    { "_Bool ui2d_graph_node_context(ui2d_graph *g, unsigned long long *id, ui2d_vec2 *at);", (void *)ui2d_graph_node_context },
    { "int ui2d_graph_hovered_link(const ui2d_graph *g);", (void *)ui2d_graph_hovered_link },
    { "void ui2d_graph_link_via_dir(ui2d_graph *g, int id, int from_pin, int to_pin, const ui2d_vec2 *pts, const ui2d_vec2 *dirs, int n);", (void *)ui2d_graph_link_via_dir },
    { "void ui2d_graph_curve(ui2d_vec2 a, ui2d_vec2 ta, _Bool pin_a, ui2d_vec2 b, ui2d_vec2 tb, _Bool pin_b, ui2d_vec2 *c1, ui2d_vec2 *c2);", (void *)ui2d_graph_curve },
    { "_Bool ui2d_graph_is_selected(const ui2d_graph *g, unsigned long long node);", (void *)ui2d_graph_is_selected },
    { "void ui2d_graph_select(ui2d_graph *g, unsigned long long node, _Bool add);", (void *)ui2d_graph_select },
    { "int ui2d_graph_selection(const ui2d_graph *g, unsigned long long *out, int max);", (void *)ui2d_graph_selection },
    { "void ui2d_graph_delete_selected(ui2d_graph *g);", (void *)ui2d_graph_delete_selected },
    { "void ui2d_graph_set_add(ui2d_graph *g, _Bool add);", (void *)ui2d_graph_set_add },
    { "void ui2d_graph_fit(const ui2d_graph *g, ui2d_graph_view *view, float w, float h, float max_zoom);", (void *)ui2d_graph_fit },
    { "ui2d_graph_stats ui2d_graph_get_stats(const ui2d_graph *g);", (void *)ui2d_graph_get_stats },
    { "void ui2d_graph_flow(ui2d_graph *g, int in_pin, int out_pin);", (void *)ui2d_graph_flow },
    { "void ui2d_graph_pin_color(ui2d_graph *g, ui2d_color c);", (void *)ui2d_graph_pin_color },
    { "void ui2d_graph_header_color(ui2d_graph *g, ui2d_color c);", (void *)ui2d_graph_header_color },
    { "void ui2d_graph_frame(ui2d_graph *g, ui2d_rect r, const char *title, ui2d_color c);", (void *)ui2d_graph_frame },
    { "_Bool ui2d_graph_node_opened(ui2d_graph *g, unsigned long long *node);", (void *)ui2d_graph_node_opened },
    { "void cg_metrics_default(cg_metrics *m);", (void *)cg_metrics_default },
    { "_Bool cg_build(cg_graph *g, const char *src, int len, const cg_metrics *m);", (void *)cg_build },
    { "void cg_free(cg_graph *g);", (void *)cg_free },
    { "const char *cg_kind_name(int kind);", (void *)cg_kind_name },
    { "int cg_rows(const cg_node *n);", (void *)cg_rows },
    { "char *cg_replace(const char *src, int len, const cg_node *n, const char *text, int *out_len);", (void *)cg_replace },
    { "char *cg_delete(const char *src, int len, const cg_node *n, int *out_len);", (void *)cg_delete },
    { "char *cg_swap(const char *src, int len, const cg_node *a, const cg_node *b, int *out_len);", (void *)cg_swap },
    { "char *cg_insert_after(const char *src, int len, const cg_node *n, const char *text, int *out_len);", (void *)cg_insert_after },
    { "char *cg_insert_first(const char *src, int len, const cg_node *head, const char *text, int *out_len);", (void *)cg_insert_first },
    { "char *cg_move_after(const char *src, int len, const cg_node *what, const cg_node *after, int *out_len);", (void *)cg_move_after },
    { "char *cg_float_in(const char *src, int len, const cg_float *f, const cg_node *after, int *out_len);", (void *)cg_float_in },
    { "char *cg_float_out(const char *src, int len, const cg_graph *g, int first, float dx, float dy, int *out_len);", (void *)cg_float_out },
    { "char *cg_float_move(const char *src, int len, const cg_float *f, float dx, float dy, int *out_len);", (void *)cg_float_move },
    { "char *cg_float_still(const char *was, const cg_graph *old, int from, int to, const char *src, int len, int *out_len);", (void *)cg_float_still },
    { "char *cg_delete_ue(const char *src, int len, const int *pos, int n, int *out_len, char *why, int whycap);", (void *)cg_delete_ue },
    { "char *cg_float_add(const char *src, int len, const cg_graph *g, int frame, const char *text, float dx, float dy, int *out_len);", (void *)cg_float_add },
    { "char *cg_node_move(const char *src, int len, const cg_graph *g, int node, float dx, float dy, int *out_len);", (void *)cg_node_move },
    { "char *cg_collapse(const char *src, int len, const cg_graph *g, const int *nodes, int n, int *name_pos, int *out_len, char *why, int whycap);", (void *)cg_collapse },
    { "char *cg_param_add(const char *src, int len, const cg_graph *g, int head, const char *decl, const char *value, int *out_len, char *why, int whycap);", (void *)cg_param_add },
    { "char *cg_param_remove(const char *src, int len, const cg_graph *g, int head, int which, int *out_len, char *why, int whycap);", (void *)cg_param_remove },
    { "int cg_params(const char *src, int len, const cg_node *head, int *pos, int max);", (void *)cg_params },
    { "int cg_values(const char *src, int len, const cg_node *n, cg_value *out, int max);", (void *)cg_values },
    { "_Bool cg_eval(const char *text, int len, const char *vars, double *out);", (void *)cg_eval },
    { "void cg_return_get(const char *src, int len, const cg_node *head, char *out, int cap);", (void *)cg_return_get },
    { "char *cg_return_set(const char *src, int len, const cg_graph *g, int head, const char *type, const char *value, int *out_len, char *why, int whycap);", (void *)cg_return_set },
    { "int cg_fields(const char *src, int len, const cg_node *n, cg_field *out, int max);", (void *)cg_fields },
    { "char *cg_field_add(const char *src, int len, const cg_node *n, const char *decl, int *out_len, char *why, int whycap);", (void *)cg_field_add },
    { "char *cg_field_remove(const char *src, int len, const cg_node *n, int which, int *out_len, char *why, int whycap);", (void *)cg_field_remove },
    { "int ed_probe(const char *path, const char *src, int len);", (void *)ed_probe },
    { "int ed_probe_count(const char *path, int line);", (void *)ed_probe_count },
    { "int ed_probe_value(const char *path, int line, const char *name, char *out, int cap);", (void *)ed_probe_value },
    { "int ed_probe_local(const char *path, int line, int i, char *out, int cap);", (void *)ed_probe_local },
    { "char *cg_tag_line(const char *src, int len, int tag_pos, int tag_end, int insert_before, const char *line, int *out_len);", (void *)cg_tag_line },
    { "void cg_tag_get(const char *line, const char *key, char *out, int cap);", (void *)cg_tag_get },
    { "void cg_frame_fit(cg_graph *g, int frame, float pad);", (void *)cg_frame_fit },
    { "int cg_sizeof(int which);", (void *)cg_sizeof },
    { "void ui2d_graph_link_via(ui2d_graph *g, int id, int from_pin, int to_pin, const ui2d_vec2 *pts, int n);", (void *)ui2d_graph_link_via },
    { "void ui2d_graph_node_alpha(ui2d_graph *g, float a);", (void *)ui2d_graph_node_alpha },
    { "void ui2d_graph_link_tint(ui2d_graph *g, ui2d_color c);", (void *)ui2d_graph_link_tint },
    { "void ui2d_graph_set_pan(ui2d_graph *g, _Bool pan);", (void *)ui2d_graph_set_pan },
    { "void ui2d_graph_pan_start(ui2d_graph *g);", (void *)ui2d_graph_pan_start },
    { "void ui2d_graph_set_wiring(ui2d_graph *g, int mode, float snap);", (void *)ui2d_graph_set_wiring },
    { "int ui2d_graph_hovered_pin(const ui2d_graph *g);", (void *)ui2d_graph_hovered_pin },
    { "void ui2d_graph_node_fold(ui2d_graph *g, _Bool folded);", (void *)ui2d_graph_node_fold },
    { "_Bool ui2d_graph_fold_toggled(ui2d_graph *g, unsigned long long *id);", (void *)ui2d_graph_fold_toggled },
    { "value *value_insert(value *list, int at, value item);", (void *)value_insert },
    { "value value_take(value *v, int at);", (void *)value_take },
    { "void value_del(value *obj, const char *key);", (void *)value_del },
    { "_Bool value_equal(const value *a, const value *b);", (void *)value_equal },
    { "opt_menu *opt_menu_new(void);", (void *)opt_menu_new },
    { "void opt_menu_free(opt_menu *m);", (void *)opt_menu_free },
    { "_Bool opt_menu_set(opt_menu *m, const char *json5, char *err, int errcap);", (void *)opt_menu_set },
    { "_Bool opt_menu_key(opt_menu *m, const char *key, _Bool down);", (void *)opt_menu_key },
    { "_Bool opt_menu_type(opt_menu *m, const char *text);", (void *)opt_menu_type },
    { "void opt_menu_update(opt_menu *m, double dt);", (void *)opt_menu_update },
    { "void opt_menu_mouse(opt_menu *m, float x, float y, _Bool down, int button);", (void *)opt_menu_mouse },
    { "void opt_menu_draw(opt_menu *m, ui2d_ctx *u, const ui2d_font *f, float x, float y, float scale);", (void *)opt_menu_draw },
    { "void opt_menu_open(opt_menu *m, _Bool open);", (void *)opt_menu_open },
    { "_Bool opt_menu_is_open(opt_menu *m);", (void *)opt_menu_is_open },
    { "void opt_menu_size(opt_menu *m, float *w, float *h);", (void *)opt_menu_size },
    { "int opt_menu_events(opt_menu *m, opt_event *out, int cap);", (void *)opt_menu_events },
    { "const char *opt_menu_errors(opt_menu *m);", (void *)opt_menu_errors },
    { "const char *opt_menu_value(opt_menu *m, const char *id, double *n);", (void *)opt_menu_value },
    { "value value_null(void);", (void *)value_null },
    { "value value_bool(_Bool b);", (void *)value_bool },
    { "value value_num(double n);", (void *)value_num },
    { "value value_str(const char *s);", (void *)value_str },
    { "value value_list(void);", (void *)value_list },
    { "value value_obj(void);", (void *)value_obj },
    { "void value_free(value *v);", (void *)value_free },
    { "value value_copy(const value *v);", (void *)value_copy },
    { "value *value_push(value *list, value item);", (void *)value_push },
    { "value *value_set(value *obj, const char *key, value item);", (void *)value_set },
    { "value *value_get(const value *obj, const char *key);", (void *)value_get },
    { "_Bool value_parse(const char *text, value *out, char *err, size_t errcap);", (void *)value_parse },
    { "char *value_write(const value *v);", (void *)value_write },
    { "char *ed_read_file(const char *path, int *len);", (void *)ed_read_file },
    { "_Bool ed_write_file(const char *path, const void *data, int len);", (void *)ed_write_file },
    { "double ed_num(const value *obj, const char *key, double def);", (void *)ed_num },
    { "const char *ed_str(const value *obj, const char *key, const char *def);", (void *)ed_str },
    { "_Bool ed_bool(const value *obj, const char *key, _Bool def);", (void *)ed_bool },
    { "void tmap_init(tmap *m, int w, int h);", (void *)tmap_init },
    { "void tmap_free(tmap *m);", (void *)tmap_free },
    { "_Bool tmap_load(tmap *m, const char *path, char *err, int errcap);", (void *)tmap_load },
    { "_Bool tmap_save(const tmap *m, const char *path);", (void *)tmap_save },
    { "void tmap_copy(tmap *to, const tmap *from);", (void *)tmap_copy },
    { "int tmap_get(const tmap *m, int layer, int x, int y);", (void *)tmap_get },
    { "_Bool tmap_set(tmap *m, int layer, int x, int y, int v);", (void *)tmap_set },
    { "_Bool tmap_paint(tmap *m, int layer, int x, int y, const tmap_stamp *s);", (void *)tmap_paint },
    { "_Bool tmap_rect(tmap *m, int layer, int x0, int y0, int x1, int y1, const tmap_stamp *s);", (void *)tmap_rect },
    { "int tmap_fill(tmap *m, int layer, int x, int y, int v);", (void *)tmap_fill },
    { "void tmap_resize(tmap *m, int w, int h);", (void *)tmap_resize },
    { "int tmap_add_layer(tmap *m, const char *name);", (void *)tmap_add_layer },
    { "void tmap_remove_layer(tmap *m, int layer);", (void *)tmap_remove_layer },
    { "int tmap_decal_add(tmap *m, int layer, const tmap_decal *d);", (void *)tmap_decal_add },
    { "void tmap_decal_remove(tmap *m, int layer, int i);", (void *)tmap_decal_remove },
    { "int tmap_decal_at(const tmap *m, int layer, double x, double y, double w, double h);", (void *)tmap_decal_at },
    { "int tmap_shape_add(tmap *m, _Bool path, const tmap_shape *s);", (void *)tmap_shape_add },
    { "void tmap_shape_remove(tmap *m, _Bool path, int i);", (void *)tmap_shape_remove },
    { "void tmap_shape_points(tmap_shape *s, const double *pts, int n);", (void *)tmap_shape_points },
    { "_Bool tmap_shape_has(const tmap_shape *s, double x, double y);", (void *)tmap_shape_has },
    { "double tmap_path_length(const tmap_shape *s);", (void *)tmap_path_length },
    { "void tmap_path_point(const tmap_shape *s, int i, double *x, double *y);", (void *)tmap_path_point },
    { "int tmap_path_points(const tmap_shape *s);", (void *)tmap_path_points },
    { "void tmap_order(const tmap *m, int *out);", (void *)tmap_order },
    { "void tmap_stamp_of(tmap_stamp *s, int a, int b, int cols);", (void *)tmap_stamp_of },
    { "int tmap_autotile(tmap *m, int layer, int x0, int y0, int x1, int y1);", (void *)tmap_autotile },
    { "const tmap_auto *tmap_auto_of(const tmap *m, int tile);", (void *)tmap_auto_of },
    { "void tmap_default_autos(tmap *m);", (void *)tmap_default_autos },
    { "void tmap_tileset_file(const tmap *m, const char *map_path, char *out, int cap);", (void *)tmap_tileset_file },
    { "const char *ed_plugin_dir(void);", (void *)ed_plugin_dir },
    { "_Bool ed_copy_file(const char *from, const char *to);", (void *)ed_copy_file },
    { "void ed_free(void *p);", (void *)free },
    { "void ed_log(const char *text);", (void *)ed_log },
    { "const char *ed_world_dir(void);", (void *)ed_world_dir },
    { "char *ed_list_files(const char *dir, const char *ext);", (void *)ed_list_files },
    { "double ed_now(void);", (void *)ed_now },
    { "unsigned ed_random(void);", (void *)ed_random },
    { "const char *ed_code_check(const char *path, const char *text, int len);", (void *)ed_code_check },
    { "const char *ed_names_check(const char *a, int alen, const char *b, int blen);", (void *)ed_names_check },
    { "char *ed_rename(const char *src, int len, int decl_pos, const char *name, int *out_len, char *why, int whycap);", (void *)ed_rename },
    { "int ed_decl_named(const char *src, int len, int from, int to, const char *name);", (void *)ed_decl_named },
    { "char *ed_rewire(const char *src, int len, int from, int to, const char *name, int old_decl, int new_decl, int *out_len, char *why, int whycap);", (void *)ed_rewire },
    { "char *ed_unwire(const char *src, int len, int from, int to, const char *name, int old_decl, int *out_len, char *why, int whycap);", (void *)ed_unwire },
    { "int ed_read_decl(const char *src, int len, int from, int to, const char *name);", (void *)ed_read_decl },
    { "int ed_library(int i, char *cat, int ccap, char *label, int lcap, char *code, int kcap);", (void *)ed_library },
    { "int ed_library_tip(const char *name, char *out, int cap);", (void *)ed_library_tip },
    { "const char *ed_diagnostics(const char *path, const char *text, int len);", (void *)ed_diagnostics },
    { "int ed_code_line(void);", (void *)ed_code_line },
    { "int ed_code_pos(void);", (void *)ed_code_pos },
    { "void ed_clipboard_set(const char *text);", (void *)ed_clipboard_set },
    { "char *ed_clipboard_get(void);", (void *)ed_clipboard_get },
    { "int cg_refs(const char *src, int len, int decl_pos, int *pos, char *kinds, int cap);", (void *)cg_refs },
    { "_Bool review_key(char *pk_hex);", (void *)review_key },
    { "_Bool review_make_key(char *pk_hex, char *err, int errcap);", (void *)review_make_key },
    { "_Bool review_is_admin(const char *pk_hex);", (void *)review_is_admin },
    { "void review_dir_of(const char *world_dir, char *out, int cap);", (void *)review_dir_of },
    { "_Bool review_version(const char *world_dir, char *out, int *nfiles);", (void *)review_version },
    { "char *review_changes(const char *world_dir, int *n);", (void *)review_changes },
    { "_Bool review_author(const char *world_dir, char *err, int errcap);", (void *)review_author },
    { "_Bool review_propose(const char *world_dir, const char *note, char *out_file, int outcap, char *err, int errcap);", (void *)review_propose },
    { "_Bool review_review(const char *world_dir, const char *proposal, _Bool accept, const char *note, char *err, int errcap);", (void *)review_review },
    { "_Bool review_update(const char *world_dir, char *err, int errcap);", (void *)review_update },
    { "_Bool review_status_of(const char *world_dir, const char *proposal, review_status *st);", (void *)review_status_of },
    { "_Bool review_authors_ok(const char *world_dir);", (void *)review_authors_ok },
    { "void ed_review_file(char *out, int cap);", (void *)ed_review_file },
    { "void ed_open(const char *path);", (void *)ed_open },
    { "void ed_open_url(const char *url);", (void *)ed_open_url },
    { "double ed_file_time(const char *path);", (void *)ed_file_time },
    { "unsigned long long ed_model_image(const char *path, int w, int h, float yaw, float pitch, float zoom, int clip, double t, int flags);", (void *)ed_model_image },
    { "unsigned char *image_read(const char *path, int *w, int *h);", (void *)image_read },
    { "void image_release(unsigned char *rgba);", (void *)image_release },
    { "unsigned char *image_decode(const void *data, int size, int *w, int *h);", (void *)image_decode },
    { "_Bool image_write(const char *path, const void *rgba, int w, int h, int stride, int quality);", (void *)image_write },
    { "unsigned long long ed_image_load(const char *path, int *w, int *h);", (void *)ed_image_load },
    { "void land_size(const land *L, double *w, double *d);", (void *)land_size },
    { "fol_settings *fol_new(void);", (void *)fol_new },
    { "void fol_free(fol_settings *s);", (void *)fol_free },
    { "void fol_check(fol_settings *s);", (void *)fol_check },
    { "_Bool fol_parse(fol_settings *s, const char *json5, char *err, int errcap);", (void *)fol_parse },
    { "char *fol_write(const fol_settings *s);", (void *)fol_write },
    { "void fol_sample(fol_settings *s, int which);", (void *)fol_sample },
    { "int fol_add_layer(fol_settings *s, int kind);", (void *)fol_add_layer },
    { "void fol_remove_layer(fol_settings *s, int i);", (void *)fol_remove_layer },
    { "void fol_swap_layers(fol_settings *s, int i, int j);", (void *)fol_swap_layers },
    { "const char *fol_kind_name(int kind);", (void *)fol_kind_name },
    { "fol_items *fol_items_new(void);", (void *)fol_items_new },
    { "void fol_items_free(fol_items *it);", (void *)fol_items_free },
    { "int fol_generate(const fol_settings *s, const land *ground, fol_items *it);", (void *)fol_generate },
    { "int fol_count(const fol_items *it, int layer);", (void *)fol_count },
    { "int fol_paint_points(fol_settings *s, int li, double x, double z, double r, double density, double strength, double yaw, unsigned *rng);", (void *)fol_paint_points },
    { "int fol_erase_points(fol_settings *s, int li, double x, double z, double r, double strength, unsigned *rng);", (void *)fol_erase_points },
    { "void fol_clear_points(fol_settings *s, int li);", (void *)fol_clear_points },
    { "void fol_paint_mask(fol_settings *s, int li, double x, double z, double r, double amount);", (void *)fol_paint_mask },
    { "void fol_set_mask(fol_settings *s, int li, int all);", (void *)fol_set_mask },
    { "void fol_render(const fol_settings *s, const fol_items *it, const land *ground, unsigned char *rgba, int w, int h, const float cam[6]);", (void *)fol_render },
    { "_Bool fol_ground_at(const fol_settings *s, const land *ground, const float cam[6], int w, int h, float sx, float sy, double hit[3]);", (void *)fol_ground_at },
    { "void land_defaults(land_settings *s);", (void *)land_defaults },
    { "void land_check(land_settings *s);", (void *)land_check },
    { "land *land_new(void);", (void *)land_new },
    { "void land_free(land *L);", (void *)land_free },
    { "_Bool land_parse(land_settings *s, land *L, const char *json5, char *err, int errcap);", (void *)land_parse },
    { "char *land_write(const land_settings *s, const land *L);", (void *)land_write },
    { "void land_build(land *L, const land_settings *s);", (void *)land_build },
    { "void land_clear_edits(land *L, const land_settings *s);", (void *)land_clear_edits },
    { "void land_recolor(land *L, const land_settings *s);", (void *)land_recolor },
    { "void land_info(const land *L, int *nx, int *nz, double *top, int *edited);", (void *)land_info },
    { "double land_height_at(const land *L, double x, double z);", (void *)land_height_at },
    { "int land_brush(land *L, const land_settings *s, int mode, double x, double z, double radius, double strength, double rate, double target);", (void *)land_brush },
    { "void land_render(const land *L, unsigned char *rgba, int w, int h, const float cam[6]);", (void *)land_render },
    { "_Bool land_project(const float cam[6], int w, int h, const double p[3], float *sx, float *sy);", (void *)land_project },
    { "_Bool land_ground_at(const land *L, const float cam[6], int w, int h, float sx, float sy, double hit[3]);", (void *)land_ground_at },
    { "unsigned long long ed_image_create(int w, int h, const void *rgba);", (void *)ed_image_create },
    { "unsigned long long ed_image_update(unsigned long long id, int w, int h, const void *rgba);", (void *)ed_image_update },
    { "void ed_image_free(unsigned long long id);", (void *)ed_image_free },
    { "int ed_model_clips(const char *path);", (void *)ed_model_clips },
    { "const char *ed_model_clip(const char *path, int i);", (void *)ed_model_clip },
    { "double ed_model_length(const char *path, int i);", (void *)ed_model_length },
    { "int ed_model_events(const char *path, int clip, double *t, char *names, int max);", (void *)ed_model_events },
    { "bool ed_model_event_set(const char *path, int clip, double t, const char *name, bool put);", (void *)ed_model_event_set },
    { "const char *ed_model_about(const char *path);", (void *)ed_model_about },
    { "int ed_model_joints(float *xy, int *parent, int max);", (void *)ed_model_joints },
};

// ---- finding and compiling them --------------------------------------------------------------------------

static void report(plug *p, const char *crash) {
    p->info.state = PLUG_CRASHED;
    SDL_strlcpy(p->info.message, crash, sizeof p->info.message);
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "plugin %s crashed (it's stopped until it compiles again): %s", p->info.name, crash);
}

static SDL_Time plugins__newest(const char *dir) {   // the newest file of a folder (its own files)
    SDL_Time t = 0;
    int n = 0;
    char **names = SDL_GlobDirectory(dir, NULL, 0, &n);
    for (int i = 0; names && i < n; i++) {
        char path[1300];
        SDL_PathInfo info;
        SDL_snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        if (SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE && info.modify_time > t) t = info.modify_time;
    }
    SDL_free(names);
    return t;
}

static void plugins__build(plugins *ps, plug *p) {   // its C² compiled (any thread: its own instance)
    char file[1100];
    SDL_snprintf(file, sizeof file, "%s/plugin.c2", p->info.dir);
    if (!p->c2) {
        p->c2 = C2_new();
        C2_set_lazy(p->c2, 1);   // each function compiled on its first call (nodegraph: 776 -> 230 ms; the c2 agent's)
        C2_runtime(p->c2, 2);    // only the runtime's parts it uses
        C2_include_dir(p->c2, p->info.dir);
        if (ps->c2_dir[0]) {
            C2_include_dir(p->c2, ps->c2_dir);
            char eng[1024];               // (and the engine's own headers that are plugins' too: vector.h)
            SDL_strlcpy(eng, ps->c2_dir, sizeof eng);
            char *cut = strstr(eng, "/3rd/c2");
            if (cut) { *cut = 0; C2_include_dir(p->c2, eng); }
        }
        C2_set_debug(p->c2, 1);               // a crash says where
        C2_set_arena(p->c2, 1, 256u << 20);   // its memory: its own (documents' too: it outlives reloads)
        C2_declare(p->c2, PLUGIN_ICONS);  // (our icons: UX_ICON_*, editor/ux/ux_icons.h)
        C2_declare(p->c2, DECLS);
        for (size_t i = 0; i < SDL_arraysize(FUNCS); i++) {
            const char *e = C2_add_function(p->c2, FUNCS[i].decl, FUNCS[i].fn);
            if (*e) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "plugin %s: %s: %s", p->info.name, FUNCS[i].decl, e);
        }
    }
    Uint64 t0 = SDL_GetPerformanceCounter();
    const char *err = C2_compile_file(p->c2, file);
    p->info.compile_ms = (SDL_GetPerformanceCounter() - t0) * 1000.0 / SDL_GetPerformanceFrequency();
    SDL_strlcpy(p->err, err ? err : "", sizeof p->err);
}
static void plugins__finish(plugins *ps, plug *p) {   // what it built, taken up (the main thread: its functions, its files())
    (void)ps;
    const char *err = p->err;
    if (*err) {
        p->info.state = PLUG_ERROR;
        SDL_strlcpy(p->info.message, err, sizeof p->info.message);
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "plugin %s: %s", p->info.name, err);
        return;
    }
    p->info.state = PLUG_OK;
    p->info.loaded = true;
    p->info.message[0] = 0;
    p->info.compiles++;
    p->files = (const char *(*)(void))C2_get(p->c2, "files");
    p->open = (void *(*)(const char *))C2_get(p->c2, "open");
    p->tab_ux = (bool (*)(ux *, void *, ui2d_rect))C2_get(p->c2, "tab_ux");
    p->inspector_ux = (bool (*)(ux *, void *))C2_get(p->c2, "inspector_ux");
    p->doc_menu_ux = (void (*)(ux *, void *))C2_get(p->c2, "doc_menu_ux");
    p->goto_pos = (void (*)(void *, int))C2_get(p->c2, "goto_pos");
    p->where_pos = (int (*)(void *))C2_get(p->c2, "where_pos");
    p->goto_line = (void (*)(void *, int))C2_get(p->c2, "goto_line");
    p->save = (bool (*)(void *, const char *))C2_get(p->c2, "save");
    p->close = (void (*)(void *))C2_get(p->c2, "close");
    p->menu = (void (*)(ux *))C2_get(p->c2, "menu_ux");
    p->info.files[0] = 0;
    if (p->files) run(p, 4, NULL);
    SDL_Log("plugin %s: compiled in %.0f ms%s%s%s", p->info.name, p->info.compile_ms, p->info.files[0] ? " (opens " : "",
            p->info.files, p->info.files[0] ? ")" : "");
}

static void plugins__compile(plugins *ps, plug *p) { plugins__build(ps, p); plugins__finish(ps, p); }

// ---- compiled at once, on workers: the queue, the needed ones first; each finished on the main thread ----------

static void plugins__drain(plugins *ps) {   // the queue's next ones built, until none is left (a worker; the main thread too, when it waits)
    for (int i; (i = SDL_AddAtomicInt(&ps->next, 1)) < ps->nqueue; ) {
        plug *p = ps->queue[i];
        if (!SDL_CompareAndSwapAtomicInt(&p->claim, 0, 1)) continue;   // (the main thread took it: it needed it now)
        plugins__build(ps, p);
        SDL_SetAtomicInt(&p->built, 1);
    }
}
static int SDLCALL plugins__worker(void *ud) { plugins__drain(ud); C2_thread_end(); return 0; }
static bool needed_first(plugins *ps, plug *p) {   // a menu of its own (the Plugins menu), or the world's files are its
    char file[1100];
    SDL_snprintf(file, sizeof file, "%s/plugin.c2", p->info.dir);
    size_t n;
    char *text = SDL_LoadFile(file, &n);
    bool menu = text && strstr(text, "menu_ux(");
    SDL_free(text);
    if (menu) return true;
    if (!ps->world_dir[0] || !p->info.files[0]) return false;
    char assets[1100];
    SDL_snprintf(assets, sizeof assets, "%s/assets", ps->world_dir);
    int k = 0;
    char **names = SDL_GlobDirectory(assets, NULL, 0, &k);
    bool used = false;
    for (int i = 0; names && i < k && !used; i++) {
        const char *dot = strrchr(names[i], '.');
        if (!dot) continue;
        char ext[32];
        SDL_snprintf(ext, sizeof ext, " %s ", dot + 1);
        char list[300];
        SDL_snprintf(list, sizeof list, " %s ", p->info.files);
        used = SDL_strcasestr(list, ext) != NULL;
    }
    SDL_free(names);
    return used;
}
static void plugins__start(plugins *ps) {   // the waiting ones queued (needed first), workers on them
    if (ps->nworkers) return;
    ps->started = true;
    free(ps->queue);
    ps->queue = calloc((size_t)ps->n + 1, sizeof *ps->queue);
    ps->nqueue = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < ps->n; i++) {
            plug *p = ps->p[i];
            if (p->info.state != PLUG_WAITING || p->queued) continue;
            if (pass == 0 && !needed_first(ps, p)) continue;
            p->queued = true; p->first = pass;
            SDL_SetAtomicInt(&p->claim, 0); SDL_SetAtomicInt(&p->built, 0);
            ps->queue[ps->nqueue++] = p;
        }
    if (ps->nqueue < 2) { for (int i = 0; i < ps->nqueue; i++) ps->queue[i]->queued = false; ps->nqueue = 0; return; }   // (one: when needed, here)
    SDL_SetAtomicInt(&ps->next, 0);
    int want = SDL_GetNumLogicalCPUCores() - 1;
    if (want > 4) want = 4;
    if (want > ps->nqueue) want = ps->nqueue;
    for (int i = 0; i < want; i++) {
        SDL_PropertiesID pr = SDL_CreateProperties();
        SDL_SetPointerProperty(pr, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, (void *)plugins__worker);
        SDL_SetStringProperty(pr, SDL_PROP_THREAD_CREATE_NAME_STRING, "plugin compile");
        SDL_SetPointerProperty(pr, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, ps);
        SDL_SetNumberProperty(pr, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 8 << 20);   // (C²'s parser: 8 MB)
        SDL_Thread *t = SDL_CreateThreadWithProperties(pr);
        SDL_DestroyProperties(pr);
        if (t) ps->workers[ps->nworkers++] = t;
    }
    if (!ps->nworkers) for (int i = 0; i < ps->nqueue; i++) ps->queue[i]->queued = false;   // (no threads: one a frame, here, as before)
}
static int plugins__take(plugins *ps) {   // the built ones finished (the main thread); the workers joined once all are
    int done = 0;
    for (int i = 0; i < ps->nqueue; i++) {
        plug *p = ps->queue[i];
        if (p->queued && SDL_GetAtomicInt(&p->built)) { p->queued = false; plugins__finish(ps, p); done++; }
    }
    if (ps->nworkers) {
        bool all = true;
        for (int i = 0; i < ps->nqueue; i++) all &= !ps->queue[i]->queued;
        if (all) { for (int i = 0; i < ps->nworkers; i++) SDL_WaitThread(ps->workers[i], NULL); ps->nworkers = 0; ps->nqueue = 0; }
    }
    return done;
}
static void plugins__now(plugins *ps, plug *p) {   // needed now: built here, or its worker waited for
    if (p->queued) {
        if (SDL_CompareAndSwapAtomicInt(&p->claim, 0, 1)) { plugins__build(ps, p); SDL_SetAtomicInt(&p->built, 1); }
        while (!SDL_GetAtomicInt(&p->built)) SDL_Delay(1);
        p->queued = false;
        plugins__finish(ps, p);
        return;
    }
    plugins__compile(ps, p);
}

// what a plugin opens, read from its text (files(void) { return "png jpg"; }) without compiling it
static bool files_of(const char *file, char *out, size_t cap) {
    size_t n;
    char *text = SDL_LoadFile(file, &n);
    if (!text) return false;
    bool ok = false;
    const char *f = strstr(text, "files(void)");
    const char *r = f ? strstr(f, "return") : NULL, *q = r ? strchr(r, '"') : NULL, *e = q ? strchr(q + 1, '"') : NULL;
    const char *brace = f ? strchr(f, '}') : NULL;
    if (q && e && brace && e < brace && (size_t)(e - q - 1) < cap) { memcpy(out, q + 1, (size_t)(e - q - 1)); out[e - q - 1] = 0; ok = true; }
    else if (!f) { out[0] = 0; ok = true; }   // (opens nothing)
    SDL_free(text);
    return ok;
}
// a string a plugin returns from a function of no arguments (title, category), read from its text: "" when none
static void string_of(const char *file, const char *fn, char *out, size_t cap) {
    out[0] = 0;
    char *text = SDL_LoadFile(file, NULL);
    if (!text) return;
    char key[64];
    SDL_snprintf(key, sizeof key, "%s(void)", fn);
    const char *f = text;                 // (the function itself: "*title(void)", not "subtitle(void)")
    while ((f = strstr(f, key)) && f > text && (SDL_isalnum((unsigned char)f[-1]) || f[-1] == '_')) f++;
    const char *r = f ? strstr(f, "return") : NULL, *q = r ? strchr(r, '"') : NULL, *e = q ? strchr(q + 1, '"') : NULL;
    const char *brace = f ? strchr(f, '}') : NULL;
    if (q && e && brace && e < brace && (size_t)(e - q - 1) < cap) { memcpy(out, q + 1, (size_t)(e - q - 1)); out[e - q - 1] = 0; }
    SDL_free(text);
}
static void names_of_plugin(plug *p) {
    char file[1200];
    SDL_snprintf(file, sizeof file, "%s/plugin.c2", p->info.dir);
    string_of(file, "title", p->info.title, sizeof p->info.title);
    string_of(file, "category", p->info.category, sizeof p->info.category);
    if (!p->info.title[0]) SDL_strlcpy(p->info.title, p->info.name, sizeof p->info.title);
    if (!p->info.category[0]) SDL_strlcpy(p->info.category, "Other", sizeof p->info.category);
}
static void ensure(plugins *ps, plug *p) { if (p->info.state == PLUG_WAITING) plugins__now(ps, p); }
void plugins_reload(plugins *ps, int i) { if (ps && i >= 0 && i < ps->n) { ps->p[i]->mtime = 0; ps->polled = 0; } }   // (compiled again at the next poll)

static void scan(plugins *ps) {           // new plugin folders
    if (!ps->dir[0]) return;
    int n = 0;
    char **names = SDL_GlobDirectory(ps->dir, NULL, 0, &n);
    for (int i = 0; names && i < n; i++) {
        char dir[1100], file[1200];
        SDL_PathInfo info;
        SDL_snprintf(dir, sizeof dir, "%s/%s", ps->dir, names[i]);
        SDL_snprintf(file, sizeof file, "%s/plugin.c2", dir);
        if (!SDL_GetPathInfo(file, &info)) continue;
        bool known = false;
        for (int j = 0; j < ps->n; j++) if (!strcmp(ps->p[j]->info.name, names[i])) known = true;
        if (known) continue;
        plug *p = calloc(1, sizeof *p);
        SDL_strlcpy(p->info.name, names[i], sizeof p->info.name);
        SDL_strlcpy(p->info.dir, dir, sizeof p->info.dir);
        p->mtime = plugins__newest(dir);
        ps->p = realloc(ps->p, sizeof *ps->p * (ps->n + 1));
        ps->p[ps->n++] = p;
        names_of_plugin(p);
        if (files_of(file, p->info.files, sizeof p->info.files) && (ps->lazy || !ps->polled)) p->info.state = PLUG_WAITING;   // (compiled on workers, or when needed)
        else plugins__compile(ps, p);
    }
    SDL_free(names);
}

static plugins *plugins_make(bool lazy);
plugins *plugins_new(void) { return plugins_make(false); }
static plugins *plugins_make(bool lazy) {
    plugins *ps = calloc(1, sizeof *ps);
    ps->lazy = lazy;
    g_ps = ps;
    const char *base = SDL_GetBasePath();
    char *cwd = SDL_GetCurrentDirectory();
    char roots[3][1024];
    SDL_strlcpy(roots[0], base ? base : "", sizeof roots[0]);
    SDL_snprintf(roots[1], sizeof roots[1], "%s../", base ? base : "");
    SDL_strlcpy(roots[2], cwd ? cwd : "", sizeof roots[2]);
    SDL_free(cwd);
    for (int i = 0; i < 3 && !ps->dir[0]; i++) {
        char probe[1200];
        SDL_PathInfo info;
        if (!roots[i][0]) continue;
        SDL_snprintf(probe, sizeof probe, "%splugins", roots[i]);
        if (!SDL_GetPathInfo(probe, &info) || info.type != SDL_PATHTYPE_DIRECTORY) continue;
        SDL_strlcpy(ps->dir, probe, sizeof ps->dir);
        SDL_snprintf(ps->c2_dir, sizeof ps->c2_dir, "%seditor/engine/3rd/c2", roots[i]);
        if (!SDL_GetPathInfo(ps->c2_dir, &info)) SDL_snprintf(ps->c2_dir, sizeof ps->c2_dir, "%sengine/3rd/c2", roots[i]);   // (an older tree: engine/ at the top)
    }
    if (!ps->dir[0]) SDL_Log("plugins: no plugins/ folder (beside the executable, a folder up, or here)");
    scan(ps);
    if (!lazy) {                          // (lazy: started with the world's folder known, plugins_set_world_dir)
        plugins__start(ps);               // (all of them now: the workers' and the main thread's, then any left, here)
        if (ps->nworkers) plugins__drain(ps);
        while (ps->nworkers) { plugins__take(ps); SDL_Delay(1); }
        for (int i = 0; i < ps->n; i++) if (ps->p[i]->info.state == PLUG_WAITING) plugins__compile(ps, ps->p[i]);
    }
    ps->polled = SDL_GetTicks() | 1;
    return ps;
}

void plugins_free(plugins *ps) {
    if (!ps) return;
    for (int i = 0; i < ps->nworkers; i++) SDL_WaitThread(ps->workers[i], NULL);   // (still compiling: done first)
    free(ps->queue);
    for (int i = 0; i < ps->n; i++) { if (ps->p[i]->c2) C2_delete(ps->p[i]->c2); free(ps->p[i]); }
    free(ps->p);
    if (g_ps == ps) g_ps = NULL;
    free(ps);
}

int plugins_poll(plugins *ps) {
    if (ps && ps->nworkers && plugins__take(ps)) return 1;   // (the workers' done ones: their extensions now known)
    if (!ps || SDL_GetTicks() - ps->polled < 250) return 0;
    bool again = !ps->polled;             // (one asked for again, or that was on a worker)
    for (int i = 0; i < ps->n; i++) again = again || !ps->p[i]->mtime;
    ps->polled = SDL_GetTicks() | 1;
    if (watch_same(ps->dir, &ps->watched) && !again) return 0;
    int before = ps->n, changed = 0;
    scan(ps);
    changed += ps->n - before;
    for (int i = 0; i < before; i++) {
        plug *p = ps->p[i];
        SDL_Time t = plugins__newest(p->info.dir);
        if (t == p->mtime) continue;
        p->mtime = t;
        names_of_plugin(p);
        if (p->queued) { p->mtime = 0; continue; }   // (on a worker now: looked at again once it's done)
        if (p->info.state == PLUG_WAITING) {   // (not compiled yet: what it opens read again)
            char file[1100];
            SDL_snprintf(file, sizeof file, "%s/plugin.c2", p->info.dir);
            if (files_of(file, p->info.files, sizeof p->info.files)) continue;
        }
        plugins__compile(ps, p);
        changed++;
    }
    return changed;
}

void plugins_set_world_dir(plugins *ps, const char *dir) {
    if (!ps) return;
    SDL_strlcpy(ps->world_dir, dir ? dir : "", sizeof ps->world_dir);
    if (ps->lazy && !ps->started) plugins__start(ps);   // (the first time: the waiting ones on workers, those this world needs first)
}
const char *plugins_dir(plugins *ps) { return ps ? ps->dir : ""; }
int plugins_count(plugins *ps) { return ps ? ps->n : 0; }
const plugin_info *plugins_at(plugins *ps, int i) { return ps && i >= 0 && i < ps->n ? &ps->p[i]->info : NULL; }

// ---- documents -------------------------------------------------------------------------------------------------

static bool has_ext(const char *list, const char *ext) {   // "pfx emitter" has "pfx"
    size_t n = strlen(ext);
    for (const char *s = list; *s;) {
        while (*s == ' ' || *s == ',') s++;
        const char *e = s;
        while (*e && *e != ' ' && *e != ',') e++;
        if ((size_t)(e - s) == n && !SDL_strncasecmp(s, ext, n)) return true;
        s = e;
    }
    return false;
}

int plugins_claim(plugins *ps, const char *path) {
    const char *dot = strrchr(path, '.'), *slash = strrchr(path, '/');
    if (!ps || !dot || (slash && dot < slash)) return -1;
    for (int i = 0; i < ps->n; i++) if (has_ext(ps->p[i]->info.files, dot + 1)) return i;
    return -1;
}

typedef struct plugins__call { plug *p; int what; plugin_doc *d; bool r; ux *x; ui2d_rect area; } plugins__call;
static void plugins__call_fn(void *ud) {
    plugins__call *c = ud;
    switch (c->what) {
    case 0: c->d->doc = c->p->open(c->d->path); break;
    case 2: c->r = c->p->save(c->d->doc, c->d->path); break;
    case 3: c->p->close(c->d->doc); break;
    case 4: { const char *f = c->p->files(); SDL_strlcpy(c->p->info.files, f ? f : "", sizeof c->p->info.files); break; }
    case 5: c->p->menu(c->x); break;
    case 6: c->r = c->p->tab_ux(c->x, c->d->doc, c->area); break;
    case 7: c->r = c->p->inspector_ux(c->x, c->d->doc); break;
    case 8: c->p->goto_line(c->d->doc, (int)c->area.x); break;
    case 10: c->p->goto_pos(c->d->doc, (int)c->area.x); break;
    case 11: c->area.x = (float)c->p->where_pos(c->d->doc); break;
    case 9: c->p->doc_menu_ux(c->x, c->d->doc); break;
    }
}
static bool run(plug *p, int what, plugin_doc *d) {   // false: it crashed (or is stopped)
    if (!p->c2 || !p->info.loaded || C2_faulted(p->c2)) return false;
    plugins__call c = { p, what, d, false };
    plug *was = current;
    current = p;
    const char *crash = C2_guard(p->c2, plugins__call_fn, &c);
    current = was;
    if (*crash) { report(p, crash); return false; }
    return what == 0 || c.r;
}

static void open_doc(plugin_doc *d) {     // (again once its plugin compiles, if it couldn't at first)
    if (d->opened || !d->p->info.loaded || !d->p->open || C2_faulted(d->p->c2)) return;
    d->opened = true;
    run(d->p, 0, d);
    if (!d->doc) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "plugin %s: couldn't open %s", d->p->info.name, d->path);
}

plugin_doc *plugins_open(plugins *ps, const char *path) {
    int i = plugins_claim(ps, path);
    if (i < 0) return NULL;
    ensure(ps, ps->p[i]);                 // (its first use: compiled now)
    plugin_doc *d = calloc(1, sizeof *d);
    d->ps = ps;
    d->p = ps->p[i];
    SDL_strlcpy(d->path, path, sizeof d->path);
    open_doc(d);
    return d;
}


// its tab on ux (the plugin's tab_ux): open and running (or its last code, when the new one doesn't compile)
bool plugins_doc_ux(plugin_doc *d) {
    if (!d) return false;
    if (!d->opened) open_doc(d);
    plug *p = d->p;
    return p->tab_ux && d->doc && p->info.loaded && !C2_faulted(p->c2) && (p->info.state == PLUG_OK || p->info.state == PLUG_ERROR);
}
void plugins_goto_pos(plugin_doc *d, int pos) {
    if (!d || !d->doc || !d->p->goto_pos) return;
    plug *p = d->p, *was = current;
    plugins__call c = { p, 10, d, false, NULL, { (float)pos, 0, 0, 0 } };
    current = p;
    const char *crash = C2_guard(p->c2, plugins__call_fn, &c);
    current = was;
    if (*crash) report(p, crash);
}
int plugins_where_pos(plugin_doc *d) {
    if (!d || !d->doc || !d->p->where_pos) return -1;
    plug *p = d->p, *was = current;
    plugins__call c = { p, 11, d, false, NULL, { -1, 0, 0, 0 } };
    current = p;
    const char *crash = C2_guard(p->c2, plugins__call_fn, &c);
    current = was;
    if (*crash) { report(p, crash); return -1; }
    return (int)c.area.x;
}
void plugins_goto_line(plugin_doc *d, int line) {   // its goto_line(doc, line), if it has one: that line's part in sight
    if (!d || !d->doc || !d->p->goto_line) return;
    plug *p = d->p;
    plugins__call c = { p, 8, d, false, NULL, { (float)line, 0, 0, 0 } };
    plug *was = current;
    current = p;
    const char *crash = C2_guard(p->c2, plugins__call_fn, &c);
    current = was;
    if (*crash) report(p, crash);
}
bool plugins_inspector_ux(plugin_doc *d, ux *x) {   // what's picked in its tab, in the Inspector (false: nothing; the node's)
    if (!plugins_doc_ux(d) || !d->p->inspector_ux) return false;
    plug *p = d->p;
    plugins__call c = { p, 7, d, false, x, { 0, 0, 0, 0 } };
    ux_push_id(x, d->path);
    plug *was = current;
    current = p;
    const char *crash = C2_guard(p->c2, plugins__call_fn, &c);
    current = was;
    ux_pop_id(x);
    if (*crash) { report(p, crash); return false; }
    return c.r;
}
bool plugins_tab_ux(plugin_doc *d, ux *x, ui2d_rect area) {   // drawn by the editor's host (its view, its ux)
    plug *p = d->p;
    if (p->info.state == PLUG_ERROR) {   // (the new code doesn't compile: the last that did goes on, its error above)
        const ux_theme *th = ux_get_theme(x);
        ui2d_rect top = ux_cut(&area, 2, th->row * 2, 4);
        ux_text_in(x, (ui2d_rect){ top.x, top.y, top.w, th->row }, "The plugin doesn't compile: its last code runs (fix it and save)", UX_MEDIUM, th->text_sm, th->c[UX_DANGER], -1);
        ux_text_in(x, (ui2d_rect){ top.x, top.y + th->row, top.w, th->row }, p->info.message, UX_MONO, th->text_sm, th->c[UX_TEXT2], -1);
    }
    plugins__call c = { p, 6, d, false, x, area };
    if (!p->c2 || C2_faulted(p->c2)) return d->dirty;
    ux_push_id(x, d->path);
    plug *was = current;
    current = p;
    const char *crash = C2_guard(p->c2, plugins__call_fn, &c);
    current = was;
    ux_pop_id(x);
    if (*crash) { report(p, crash); return d->dirty; }
    if (p->info.state == PLUG_OK || p->info.state == PLUG_ERROR) d->dirty = c.r;
    return d->dirty;
}

bool plugins_save(plugin_doc *d) {
    if (!d || !d->doc || !d->p->save) return false;
    bool ok = run(d->p, 2, d);
    SDL_Log(ok ? "%s: saved %s" : "%s: couldn't save %s", d->p->info.name, d->path);
    if (ok) d->dirty = false;
    return ok;
}

void plugins_close(plugin_doc *d) {
    if (!d) return;
    if (d->doc && d->p->close) run(d->p, 3, d);
    free(d);
}

const char *plugins_doc_path(plugin_doc *d) { return d ? d->path : ""; }
bool plugins_doc_dirty(plugin_doc *d) { return d && d->dirty; }

// ---- the editor's menu: a plugin's own items ----------------------------------------------------------------

bool plugins_has_menu(plugins *ps, int i) { return ps && i >= 0 && i < ps->n && ps->p[i]->info.loaded && ps->p[i]->menu && !C2_faulted(ps->p[i]->c2); }
bool plugins_has_doc_menu(plugin_doc *d) { return d && d->p && d->p->info.state == PLUG_OK && d->p->doc_menu_ux; }
void plugins_doc_menu(plugin_doc *d, ux *x) {   // its document's items (doc_menu_ux), in the Plugins menu while it's in view
    if (!plugins_has_doc_menu(d)) return;
    plug *p = d->p;
    plugins__call c = { p, 9, d, false, x, { 0, 0, 0, 0 } };
    plug *was = current;
    current = p;
    const char *crash = C2_guard(p->c2, plugins__call_fn, &c);
    current = was;
    if (*crash) report(p, crash);
}
void plugins_menu(plugins *ps, int i, ux *x) {
    if (!plugins_has_menu(ps, i)) return;
    plug *p = ps->p[i];
    plugins__call c = { p, 5, NULL, false, x, { 0 } };
    plug *was = current;
    current = p;
    const char *crash = C2_guard(p->c2, plugins__call_fn, &c);
    current = was;
    if (*crash) report(p, crash);
}
bool plugins_take_open(plugins *ps, char *out, size_t cap) {
    (void)ps;
    if (!g_open[0]) return false;
    SDL_strlcpy(out, g_open, cap);
    g_open[0] = 0;
    return true;
}

// ---- compiled when needed -----------------------------------------------------------------------------------

plugins *plugins_new_lazy(void) {
    plugins *ps = plugins_make(true);
    return ps;
}
int plugins_compile(plugins *ps, int max) {
    if (!ps) return 0;
    int done = plugins__take(ps);         // (the workers' done ones; while they work, nothing more here)
    if (ps->nworkers) return done;
    for (int i = 0; ps && i < ps->n && (max < 0 || done < max); i++)
        if (ps->p[i]->info.state == PLUG_WAITING) { plugins__compile(ps, ps->p[i]); done++; }
    return done;
}
int plugins_pending(plugins *ps) {
    int n = 0;
    for (int i = 0; ps && i < ps->n; i++) n += ps->p[i]->info.state == PLUG_WAITING;
    return n;
}
