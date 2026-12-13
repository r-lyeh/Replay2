// tests.c: replay2 --test (with the pixel test in replay.c). Headless, no GPU needed for these.
#include "tests.h"
#include "sounds.h"
#include "../browser.h"
#include "../engine/draw2d.h"
#include "../engine/world.h"
#include "../engine/components.h"
#include "../engine/meshes.h"
#include "../engine/particles.h"
#include "../engine/sfxr.h"
#include "../engine/atlas.h"
#include "../engine/tilemap.h"
#include "../engine/dialog.h"
#include "../thumbs.h"
#include "../engine/cgscope.h"
#include "../engine/image.h"
#include "../engine/gen.h"
#include "../engine/audio.h"
#include "../plugins.h"
#include "../engine/code.h"
#include "../engine/timeline.h"
#include "../engine/flock.h"
#include "../engine/soundgraph.h"
#include "../engine/bullets.h"
#include "../engine/options.h"
#include "../ux/ux.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

// ---- the report: a line a test, "[    ] test: world" while it runs, then "[ ok ]" or "[fail]" over it; what a
// test says on the way (a failed check, a warning) on lines of their own under it; a summary at the end
static struct { const char *name; bool open, said; int total, ok; char failed[512]; bool verbose; } R;
void tests_start(const char *name) {
    R.name = name; R.open = true; R.said = false; R.total++;
    printf("[    ] test: %s\r", name);
    fflush(stdout);
}
void tests_note(const char *fmt, ...) {
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    SDL_vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    if (R.open && !R.said) { printf("[    ] test: %s\n", R.name); R.said = true; }   // (the test's line first, kept)
    printf("%s\n", msg);
    fflush(stdout);
}
int tests_end(bool ok, const char *fmt, ...) {
    char msg[1024] = "";
    va_list ap;
    va_start(ap, fmt);
    if (fmt) SDL_vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    printf("%s test: %s%s%s\n", ok ? "[ ok ]" : "[fail]", R.name ? R.name : "?", *msg ? ": " : "", msg);
    fflush(stdout);
    if (ok) R.ok++;
    else if (R.name) { if (R.failed[0]) SDL_strlcat(R.failed, ", ", sizeof R.failed); SDL_strlcat(R.failed, R.name, sizeof R.failed); }
    R.open = false;
    return ok ? 0 : 1;
}
int tests_summary(void) {
    int pc = R.total ? (int)(100.0 * R.ok / R.total) : 100;   // (rounded down: 99% until all pass)
    if (R.ok == R.total) printf("100%% passed: %d/%d tests\n", R.ok, R.total);
    else printf("%d%% passed: %d/%d tests (failed: %s)\n", pc, R.ok, R.total, R.failed);
    fflush(stdout);
    return R.ok == R.total ? 0 : 1;
}

static int failed, passed;
#define CHECK(cond, ...) do { if (cond) passed++; else { char m_[768]; failed++; SDL_snprintf(m_, sizeof m_, __VA_ARGS__); \
                                                        tests_note("  FAILED %s:%d: %s", __FILE__, __LINE__, m_); } } while (0)
#define SUITE_END() tests_end(failed == 0, failed ? "%d checks, %d failed" : "%d checks", passed + failed, failed)

// every component of every node of a against b's (paths and values)
static int compare(world *a, world *b, node_h na, node_h nb) {
    int diffs = 0;
    char path[512];
    world_path(a, na, path, sizeof path);
    if (world_ncomps(a, na) != world_ncomps(b, nb)) { tests_note("  %s: %d components against %d", path, world_ncomps(a, na), world_ncomps(b, nb)); diffs++; }
    for (int i = 0; i < world_ncomps(a, na); i++) {
        int ka = world_comp(a, na, i), kb = world_kind(b, world_kind_name(a, ka), false);
        value va = world_to_value(a, na, ka), vb = world_to_value(b, nb, kb);
        if (!value_equal(&va, &vb)) { tests_note("  %s/%s differs", path, world_kind_name(a, ka)); diffs++; }
        value_free(&va); value_free(&vb);
    }
    node_h ca = world_first(a, na), cb = world_first(b, nb);
    for (; ca.idx && cb.idx; ca = world_next(a, ca), cb = world_next(b, cb)) {
        if (strcmp(world_name(a, ca), world_name(b, cb))) { tests_note("  %s: child %s against %s", path, world_name(a, ca), world_name(b, cb)); diffs++; continue; }
        diffs += compare(a, b, ca, cb);
    }
    if (ca.idx || cb.idx) { tests_note("  %s: children differ in number", path); diffs++; }
    return diffs;
}

// deliberate errors: between expect_begin() and expect_end() the log's warnings and errors are counted, not
// printed (a test checks that they came); the rest of the log goes on as before
static int expecting, expected;
static SDL_LogOutputFunction log_prev;
static void *log_prev_ud;
static void SDLCALL test_log(void *ud, int cat, SDL_LogPriority p, const char *msg) {
    (void)ud; (void)cat;
    if (expecting && p >= SDL_LOG_PRIORITY_WARN) { expected++; return; }
    if (p >= SDL_LOG_PRIORITY_WARN || R.verbose) tests_note("  log: %s", msg);   // (the rest, "compiled in 80 ms"...: quiet)
}
void tests_init(bool verbose) {
    R.verbose = verbose;
    if (!log_prev) { SDL_GetLogOutputFunction(&log_prev, &log_prev_ud); SDL_SetLogOutputFunction(test_log, NULL); }
}
static void expect_begin(void) {
    tests_init(R.verbose);
    expecting++;
    expected = 0;
}
static int expect_end(void) { expecting--; return expected; }

// pong's systems, compiled once for every test that plays pong (code_set_world: whichever world it plays)
static code *pong;
static code *pong_code(world *w) {
    if (!pong) pong = code_new(w);
    else code_set_world(pong, w);
    return pong;
}
void tests_done(void) {
    code_free(pong);
    pong = NULL;
    if (log_prev) { SDL_SetLogOutputFunction(log_prev, log_prev_ud); log_prev = NULL; }
}

static char *slurp(const char *path) {
    size_t n;
    char *s = SDL_LoadFile(path, &n);
    return s;
}

static void rmtree(const char *dir) {
    char cmd[2048];
#ifdef _WIN32
    SDL_snprintf(cmd, sizeof cmd, "rmdir /s /q \"%s\" 2>nul", dir);
#else
    SDL_snprintf(cmd, sizeof cmd, "rm -rf \"%s\"", dir);
#endif
    (void)!system(cmd);
}

int tests_world(const char *pongdir) {
    tests_start("world");
    const char *pong = pongdir;
    failed = passed = 0;
    char err[512], tmp1[1024], tmp2[1024];
    const char *pref = SDL_GetPrefPath("replay2", "tests");
    SDL_snprintf(tmp1, sizeof tmp1, "%sworld1", pref ? pref : "./");
    SDL_snprintf(tmp2, sizeof tmp2, "%sworld2", pref ? pref : "./");
    SDL_free((void *)pref);
    rmtree(tmp1); rmtree(tmp2);

    // load
    world *w = world_new();
    bool ok = world_load(w, pong, err, sizeof err);
    CHECK(ok, "loading %s: %s", pong, err);
    CHECK(world_node_count(w) > 20, "pong has %d nodes", world_node_count(w));
    kinds k = components_kinds(w);
    node_h left = world_at(w, "/objects/left");
    CHECK(left.idx != 0, "/objects/left");
    const c_transform *t = world_get(w, left, k.transform);
    CHECK(t && t->x == -280 && t->y == 0 && t->sx == 1, "left's transform");
    const c_color *c = world_get(w, left, k.color);
    CHECK(c && c->r == 120 && c->g == 220 && c->b == 255 && c->a == 255, "left's color");
    const c_paddle *p = world_get(w, left, k.paddle);
    CHECK(p && p->player == 1 && !strcmp(world_str(w, p->up), "w"), "left's paddle");
    int arena = world_kind(w, "arena", false);
    const value *a = world_get_value(w, world_at(w, "/data/rules"), arena);
    CHECK(a && a->kind == V_OBJ && value_get(a, "w") && value_get(a, "w")->n == 600, "rules.arena (a value kind)");
    const c_text *txt = world_get(w, world_at(w, "/objects/hud/help"), k.text);
    CHECK(txt && strstr(world_str(w, txt->value), "W / S"), "a text given as a lone string");
    char path[256];
    world_path(w, world_at(w, "/objects/hud/banner/countdown"), path, sizeof path);
    CHECK(!strcmp(path, "/objects/hud/banner/countdown"), "path: %s", path);
    CHECK(!world_changed(w), "nothing changed after loading");

    // save all, load again: the same world; save that: the same bytes
    int n1 = world_save(w, tmp1, true);
    CHECK(n1 >= 60, "saved %d files", n1);
    world *w2 = world_new();
    CHECK(world_load(w2, tmp1, err, sizeof err), "reloading: %s", err);
    CHECK(compare(w, w2, world_root(w), world_root(w2)) == 0, "the reloaded world is the same");
    int n2 = world_save(w2, tmp2, true);
    CHECK(n1 == n2, "%d files, then %d", n1, n2);
    int same = 0, total = 0;
    const char *files[] = { "objects/left/transform.json5", "objects/ball/color.json5", "data/rules/arena.json5", "config/net.json5",
                            "objects/hud/help/text.json5", "classes/paddle/down.json5", "data/rules/speedup.json5", "objects/hud/banner/hidden.json5" };
    for (int i = 0; i < (int)(sizeof files / sizeof files[0]); i++) {
        char f1[1200], f2[1200];
        SDL_snprintf(f1, sizeof f1, "%s/%s", tmp1, files[i]);
        SDL_snprintf(f2, sizeof f2, "%s/%s", tmp2, files[i]);
        char *s1 = slurp(f1), *s2 = slurp(f2);
        total++;
        if (s1 && s2 && !strcmp(s1, s2)) same++;
        else tests_note("  %s differs", files[i]);
        SDL_free(s1); SDL_free(s2);
    }
    CHECK(same == total, "byte-exact saves: %d of %d", same, total);
    char f[1200];
    SDL_snprintf(f, sizeof f, "%s/objects/left/transform.json5", tmp1);
    char *s = slurp(f);
    CHECK(s && !strcmp(s, "{ x: -280 }\n"), "canonical text: %s", s ? s : "(none)");
    SDL_free(s);

    // nothing changed: nothing written; one change: one file
    CHECK(world_save(w2, tmp2, false) == 0, "an unchanged world writes nothing");
    node_h ball = world_at(w2, "/objects/ball");
    world_commit(w2, "move the ball");
    world_set_f(w2, ball, k.transform, "x", 12.5f);
    CHECK(world_changed(w2), "changed after a write");
    CHECK(world_save(w2, tmp2, false) == 1, "one change writes one file");
    SDL_snprintf(f, sizeof f, "%s/objects/ball/transform.json5", tmp2);
    s = slurp(f);
    CHECK(s && !strcmp(s, "{ x: 12.5 }\n"), "the changed file: %s", s ? s : "(none)");
    SDL_free(s);

    // undo / redo, a drag is one change, value kinds too
    world_commit(w2, "drag");
    for (int i = 1; i <= 10; i++) world_set_f(w2, ball, k.transform, "y", (float)i);
    const c_transform *bt = world_get(w2, ball, k.transform);
    CHECK(bt->y == 10, "dragged to 10");
    CHECK(!strcmp(world_undo_label(w2), "drag"), "undo label: %s", world_undo_label(w2));
    CHECK(world_undo(w2) && bt->y == 0 && bt->x == 12.5f, "undo the drag at once: y %g x %g", bt->y, bt->x);
    CHECK(world_undo(w2) && bt->x == 0, "undo the move: x %g", bt->x);
    CHECK(!world_undo(w2), "nothing more to undo");
    CHECK(world_redo(w2) && bt->x == 12.5f && bt->y == 0, "redo the move");
    CHECK(world_redo(w2) && bt->y == 10, "redo the drag");
    world_undo(w2);
    world_commit(w2, "edit arena");
    node_h rules = world_at(w2, "/data/rules");
    value v = value_copy(world_get_value(w2, rules, arena));
    value_set(&v, "w", value_num(640));
    world_set_value(w2, rules, arena, &v);
    value_free(&v);
    CHECK(value_get(world_get_value(w2, rules, arena), "w")->n == 640, "a value kind written");
    CHECK(!world_redo(w2), "a write after undo drops the redo");
    CHECK(world_undo(w2) && value_get(world_get_value(w2, rules, arena), "w")->n == 600, "a value kind undone");
    CHECK(bt->y == 0 && bt->x == 12.5f, "the earlier state is intact");

    // a bad file: an error with its place, the rest still loads
    char bad[1200];
    SDL_snprintf(bad, sizeof bad, "%s/objects/ball/rect.json5", tmp2);
    SDL_SaveFile(bad, "{ w: 10, h: }", 13);
    world *w3 = world_new();
    CHECK(!world_load(w3, tmp2, err, sizeof err) && strstr(err, "rect.json5") && strstr(err, "1:"), "an error with its file and line: %s", err);
    CHECK(world_at(w3, "/objects/right").idx != 0, "the rest loaded");

    // path patterns (world_select, world_match)
    node_h found[64];
    int nobj = world_select(w, "/objects/*", found, 64), nall = world_select(w, "/**", NULL, 0), nb = world_select(w, "/objects/b?ll", found, 64);
    CHECK(nobj >= 3 && nb == 1 && nall == world_node_count(w), "patterns: /objects/* %d, /objects/b?ll %d, /** %d of %d", nobj, nb, nall, world_node_count(w));
    CHECK(world_match("/objects/**", "/objects/field/net") && world_match("/objects/**", "/objects") && !world_match("/objects/*", "/objects/field/net") && world_match("/**/net", "/objects/field/net"), "** matches none or more names");

    // subtrees: saved as a value, mounted elsewhere the same; a diff patched on makes one the other
    value sub = world_save_subtree(w, world_at(w, "/objects"));
    CHECK(world_load_at(w, "/copy/here", &sub, err, sizeof err), "mounted: %s", err);
    value again = world_save_subtree(w, world_at(w, "/copy/here"));
    CHECK(value_equal(&sub, &again), "the same subtree where it was mounted");
    world_set_f(w, world_at(w, "/copy/here/ball"), world_kind(w, "transform", false), "x", 77);
    world_spawn(w, "/copy/here/extra");
    value changed = world_save_subtree(w, world_at(w, "/copy/here")), ops = world_diff(&sub, &changed);
    CHECK(ops.count == 2, "the diff: the moved ball and the new node (%d changes)", ops.count);
    CHECK(world_patch(w, "/objects", &ops, err, sizeof err), "patched: %s", err);
    value patched = world_save_subtree(w, world_at(w, "/objects"));
    CHECK(value_equal(&patched, &changed), "patched, it's the other");
    value_free(&sub); value_free(&again); value_free(&changed); value_free(&ops); value_free(&patched);

    // classes: /classes/<name>'s components the defaults (a member description gives its value); the node's own kept
    value cls;
    char cerr[200];
    value_parse("{ c: { life: { type: 'number', value: 1.5, min: 0.2 }, rect: { w: 4, h: 4 } } }", &cls, cerr, sizeof cerr);
    world_load_at(w, "/classes/shot", &cls, err, sizeof err);
    value_free(&cls);
    node_h shot = world_spawn(w, "/objects/shot1");
    world_attach(w, shot, world_kind(w, "rect", false));
    world_set_f(w, shot, world_kind(w, "rect", false), "w", 9);
    int filled = world_class_fill(w, shot, "shot");
    const value *life = world_get_value(w, shot, world_kind(w, "life", false));
    const c_rect *sr = world_get(w, shot, world_kind(w, "rect", false));
    CHECK(filled == 1 && life && life->kind == V_NUM && life->n == 1.5 && sr && sr->w == 9, "a class's defaults filled in, the node's own kept (%d)", filled);
    world_remove(w, shot); world_remove(w, world_at(w, "/classes/shot"));

    // the layout's rules: /tmp in no snapshot or hash, nor saved; /entities not saved
    uint64_t h0 = world_hash(w);
    world_snap *sn = world_snapshot(w);
    node_h scratch = world_spawn(w, "/tmp/scratch");
    world_set_f(w, scratch, world_kind(w, "transform", false), "x", 5);
    world_set_f(w, world_spawn(w, "/entities/shot"), world_kind(w, "transform", false), "x", 6);
    CHECK(world_temporary(w, scratch) && !world_kept(w, world_at(w, "/entities/shot")) && world_kept(w, world_at(w, "/objects/ball")), "/tmp temporary, /entities not kept");
    world_remove(w, world_at(w, "/entities"));
    CHECK(world_hash(w) == h0, "/tmp isn't in the hash");
    world_restore(w, sn);
    CHECK(world_at(w, "/tmp/scratch").idx != 0, "a restore leaves /tmp alone");
    world_snap_free(sn);
    {   // incremental snapshots: what didn't change since the last one shared with it; each restores alone
        uint64_t ha = world_hash(w);
        world_snap *a = world_snapshot(w);
        world_set_f(w, world_at(w, "/objects/ball"), world_kind(w, "transform", false), "x", 123);
        uint64_t hb = world_hash(w);
        world_snap *b = world_snapshot_since(w, a);
        world_set_f(w, world_at(w, "/objects/ball"), world_kind(w, "transform", false), "x", 456);
        CHECK(world_snap_bytes(b) * 2 < world_snap_bytes(a), "an incremental snapshot: one row copied (%zu bytes, the whole one %zu)", world_snap_bytes(b), world_snap_bytes(a));
        world_snap_free(a);                // (b's shared rows outlive a)
        world_restore(w, b);
        CHECK(world_hash(w) == hb && hb != ha, "the incremental one restores the world as it was, its first gone");
        world_snap_free(b);
    }
    world_set_f(w, world_spawn(w, "/entities/shot"), world_kind(w, "transform", false), "x", 6);
    world_save(w, tmp1, true);
    SDL_PathInfo pi;
    char tf[1200], ef[1200];
    SDL_snprintf(tf, sizeof tf, "%s/tmp", tmp1); SDL_snprintf(ef, sizeof ef, "%s/entities", tmp1);
    CHECK(!SDL_GetPathInfo(tf, &pi) && !SDL_GetPathInfo(ef, &pi), "neither /tmp nor /entities written");

    world_free(w3); world_free(w2); world_free(w);
    rmtree(tmp1); rmtree(tmp2);
    return SUITE_END();
}

static void write_file(const char *path, const char *text) { SDL_SaveFile(path, text, strlen(text)); }

// breakpoints: the host's loop while stopped, played by a script (where it stopped, then what to do next)
static struct { code *c; int n, lines[8], go[8]; char locals[8][512]; bool polled_nothing[8]; const char *remove_file; } BT;
static void bt_loop(void *ud) {
    (void)ud;
    int k = BT.n < 8 ? BT.n : 7;
    char f[1024];
    code_stopped(BT.c, f, sizeof f, &BT.lines[k]);
    code_break_locals(BT.c, BT.locals[k], sizeof BT.locals[k]);
    BT.polled_nothing[k] = code_break_waiting(BT.c) && code_poll(BT.c) == 0;
    if (BT.remove_file && BT.n == 2) code_break_set(BT.c, BT.remove_file, 6, false);   // (taken off while stopped)
    BT.n++;
    code_break_go(BT.c, BT.go[k] ? BT.go[k] : 1);
}

int tests_breakpoints(const char *pongdir) {
    tests_start("breakpoints");
    int passed = 0, failed = 0;
    char err[512];
    world *w = world_new();
    CHECK(world_load(w, pongdir, err, sizeof err), "loading %s: %s", pongdir, err);
    code *c = code_new(w);
    memset(&BT, 0, sizeof BT);
    BT.c = c;
    code_break_loop(c, bt_loop, NULL);
    char file[1200];
    SDL_snprintf(file, sizeof file, "%s/systems/score/system.c2", pongdir);
    // score's tick: 5 rp_node *s = ..., 6 long long l = ..., r = ..., 7 rp_set_str(...left...), 8 rp_set_str(...right...)
    code_break_set(c, file, 6, true);
    CHECK(code_break_has(c, file, 6) && code_break_has(c, "systems/score/system.c2", 6), "a breakpoint, by any path to its file");
    BT.go[0] = 3;                         // (over: the next line)
    BT.go[1] = 1;                         // (then on)
    code_tick(c, 1 / 60.0);
    CHECK(BT.n == 2 && BT.lines[0] == 6 && BT.lines[1] == 7, "a tick stops at the breakpoint, then over to the next line (%d stops: %d, %d)", BT.n, BT.lines[0], BT.lines[1]);
    CHECK(strstr(BT.locals[0], "s = ") && strstr(BT.locals[1], "l = ") && strstr(BT.locals[1], "r = "), "its variables, as it runs (%s | %s)", BT.locals[0], BT.locals[1]);
    CHECK(BT.polled_nothing[0] && BT.polled_nothing[1], "stopped: nothing compiles (the stopped code is running)");
    CHECK(!code_stopped(c, NULL, 0, NULL), "on: the tick finished");
    BT.remove_file = file;                // (the next stop takes it off)
    code_tick(c, 1 / 60.0);
    CHECK(BT.n == 3 && BT.lines[2] == 6, "the next tick stops there again (%d stops)", BT.n);
    code_tick(c, 1 / 60.0);
    CHECK(BT.n == 3 && !code_break_has(c, file, 6), "taken off: the tick runs through");
    bool fine = false;
    for (int i = 0; i < code_count(c); i++) if (!strcmp(code_at(c, i)->name, "score")) fine = code_at(c, i)->state == SYS_OK;
    CHECK(fine, "the system ran on fine all along (no crash, no stop left)");
    code_break_loop(c, NULL, NULL);
    // a breakpoint follows its statement: lines added above it, taken off; gone: it stays, on what's there now
    char tdir[1200], tfile[1300];
    SDL_snprintf(tdir, sizeof tdir, "%s/rp2_bp_test/systems/x", SDL_GetBasePath());
    SDL_CreateDirectory(tdir);
    SDL_snprintf(tfile, sizeof tfile, "%s/system.c2", tdir);
    write_file(tfile, "void tick(rp_world *w, double dt) {\n    int a = 1;\n    int b = a + 1;\n}\n");
    code_break_set(c, tfile, 3, true);
    write_file(tfile, "// two lines\n// above it\nvoid tick(rp_world *w, double dt) {\n    int a = 1;\n    int b = a + 1;\n}\n");
    code_break_follow(c, tfile);
    CHECK(code_break_has(c, tfile, 5) && !code_break_has(c, tfile, 3), "lines added above: it follows its statement (to 5)");
    write_file(tfile, "void tick(rp_world *w, double dt) {\n    int b = 1 + 1;\n}\n");
    code_break_follow(c, tfile);
    CHECK(code_break_has(c, tfile, 5), "its statement changed: it stays where it was");
    int found = 0;
    for (int i = 0; i < code_break_count(c); i++) { char f[1300]; int l; if (code_break_at(c, i, f, sizeof f, &l) && code_break_same(f, tfile)) found++; }
    CHECK(found == 1, "listed (to be kept between sessions): its file and line");
    code_break_set(c, tfile, 5, false);
    char troot[1300];
    SDL_snprintf(troot, sizeof troot, "%s/rp2_bp_test", SDL_GetBasePath());
    rmtree(troot);
    // go to definition: where a name is declared, by its shape (a local hides a global; calls and uses aren't declarations)
    const char *src =
        "#define WIDE 40\n"
        "typedef struct { int a; } pair;\n"
        "static double speed = 2;   // speed (a comment) \n"
        "int helper(int x, const char *name);\n"
        "int helper(int x, const char *name) {\n"
        "    return x + (int)speed;\n"
        "}\n"
        "void tick(rp_world *w, double dt) {\n"
        "    double speed = dt * WIDE;\n"
        "    for (int i = 0; i < 3; i++) speed += helper(i, \"speed\");\n"
        "    pair p = { 1 };\n"
        "}\n";
    #define AT(str) (int)(strstr(src, str) - src)
    CHECK(code_definition(src, "WIDE", -1) == AT("WIDE 40"), "#define");
    CHECK(code_definition(src, "pair", -1) == AT("pair;"), "typedef struct {...} name;");
    CHECK(code_definition(src, "helper", AT("helper(i,")) == AT("helper(int x, const char *name) {"), "a function: its body, the nearest before");
    CHECK(code_definition(src, "helper", 0) == AT("helper(int x, const char *name);"), "before it: its declaration, the first after");
    CHECK(code_definition(src, "speed", AT("speed +=")) == AT("speed = dt"), "a local hides the global");
    CHECK(code_definition(src, "speed", AT("speed;")) == AT("speed = 2"), "in another function: the global");
    CHECK(code_definition(src, "x", AT("x + ")) == AT("x, const char *name) {"), "a parameter");
    CHECK(code_definition(src, "i", AT("i < 3")) == AT("i = 0"), "a for's variable");
    CHECK(code_definition(src, "p", -1) == AT("p = { 1 }"), "a variable of a typedef'd type");
    CHECK(code_definition(src, "tick", -1) == AT("tick("), "a function");
    CHECK(code_definition(src, "dt", -1) == AT("dt) {"), "the last parameter");
    CHECK(code_definition(src, "nothing", -1) < 0 && code_definition(src, "rp_world", -1) < 0, "none: -1 (a type used isn't declared here)");
    char word[64];
    CHECK(code_word_at(src, AT("elper(i,") , word, sizeof word) == AT("helper(i,") && !strcmp(word, "helper"), "the word at a byte: %s", word);
    #undef AT
    code_free(c);
    world_free(w);
    return tests_end(!failed, NULL);
}

static double num_at(world *w, const char *path, const char *kind) {
    const value *v = world_get_value(w, world_at(w, path), world_kind(w, kind, false));
    return v && v->kind == V_NUM ? v->n : -1;
}

int tests_code(const char *pongdir) {
    tests_start("systems");
    const char *pong = pongdir;
    failed = passed = 0;
    char err[512];

    // pong: its systems compile, and it plays
    world *w = world_new();
    CHECK(world_load(w, pong, err, sizeof err), "loading %s: %s", pong, err);
    code *c = pong_code(w);
    CHECK(code_count(c) == 5, "pong has %d systems", code_count(c));
    const char *order[] = { "input", "paddles", "ball", "score", "banner" };
    for (int i = 0; i < 5 && i < code_count(c); i++) {
        const code_system *s = code_at(c, i);
        CHECK(!strcmp(s->name, order[i]), "system %d is %s, not %s (systems/order.json5)", i, s->name, order[i]);
        CHECK(s->state == SYS_OK, "%s compiles: %s", s->name, s->message);
    }
    kinds k = components_kinds(w);
    node_h ball = world_at(w, "/objects/ball"), left = world_at(w, "/objects/left"), right = world_at(w, "/objects/right");
    node_h banner = world_at(w, "/objects/hud/banner"), hudl = world_at(w, "/objects/hud/left"), hudr = world_at(w, "/objects/hud/right");
    const c_transform *bt = world_get(w, ball, k.transform), *lt = world_get(w, left, k.transform), *rt = world_get(w, right, k.transform);
    const c_vel *bv = world_get(w, ball, k.vel);
    float x0 = bt->x, vx0 = bv->x;
    world_commit(w, "play");
    int depth = world_undo_depth(w);
    uint32_t writes = world_writes(w);
    for (int i = 0; i < 30; i++) code_tick(c, 1 / 60.0);
    CHECK(fabsf(bt->x - (x0 + vx0 * 0.5f)) < 1, "the ball moves: x %g after 0.5 s at %g", bt->x, vx0);
    CHECK(rt->y != 0, "the computer moves the right paddle (y %g)", rt->y);
    float ly = lt->y;
    code_key(c, "w", true, 1);
    const value *held = world_get_value(w, world_at(w, "/data/input/p1"), world_kind(w, "held", false));
    CHECK(held && value_get(held, "w") && value_get(held, "w")->b, "w held: /data/input/p1 held.w");
    for (int i = 0; i < 20; i++) code_tick(c, 1 / 60.0);
    CHECK(lt->y < ly - 50, "w moves the left paddle up: y %g, was %g", lt->y, ly);
    code_key(c, "w", false, 1);
    held = world_get_value(w, world_at(w, "/data/input/p1"), world_kind(w, "held", false));
    CHECK(held && !value_get(held, "w"), "w let go: held.w gone");
    int ticks = 0;
    while (num_at(w, "/data/score", "left") + num_at(w, "/data/score", "right") < 1 && ticks < 60 * 60) { code_tick(c, 1 / 60.0); ticks++; }
    double sl = num_at(w, "/data/score", "left"), sr = num_at(w, "/data/score", "right");
    CHECK(sl + sr == 1, "a point scored in %d ticks: %g - %g", ticks, sl, sr);
    code_tick(c, 1 / 60.0);
    const c_text *tl = world_get(w, hudl, k.text), *tr = world_get(w, hudr, k.text);
    char want[16];
    SDL_snprintf(want, sizeof want, "%g", sr);
    CHECK(tl && tr && !strcmp(world_str(w, tr->value), want), "the HUD shows it: %s - %s", tl ? world_str(w, tl->value) : "?", tr ? world_str(w, tr->value) : "?");
    int over = world_kind(w, "over", false);
    ticks = 0;
    const value *ov;
    while ((ov = world_get_value(w, world_at(w, "/data/score"), over)) && ov->kind != V_STR && ticks < 60 * 60 * 10) { code_tick(c, 1 / 60.0); ticks++; }
    CHECK(ov && ov->kind == V_STR, "the game ends (%d ticks more)", ticks);
    code_tick(c, 1 / 60.0);
    const c_text *bn = world_get(w, banner, k.text);
    CHECK(!world_has(w, banner, k.hidden), "the banner shows (its hidden component removed)");
    CHECK(bn && strstr(world_str(w, bn->value), " wins ") && strstr(world_str(w, bn->value), "7"), "the banner says: %s", bn ? world_str(w, bn->value) : "?");
    code_key(c, "space", true, 1);
    code_tick(c, 1 / 60.0);
    code_key(c, "space", false, 1);
    code_tick(c, 1 / 60.0);
    CHECK(num_at(w, "/data/score", "left") == 0 && num_at(w, "/data/score", "right") == 0, "space plays again: the score is 0 - 0");
    const c_hidden *hid = world_get(w, banner, k.hidden);
    CHECK(hid && hid->on, "the banner hides again");
    for (int i = 0; i < 1000; i++) code_tick(c, 1 / 60.0);
    // Stop: the play is one undo step, and taking it back gives the world as loaded
    CHECK(world_undo_depth(w) > depth && world_undo_depth(w) < depth + 200, "the play recorded, its writes merged: %d changes", world_undo_depth(w) - depth);
    CHECK(!strcmp(world_undo_label(w), "play"), "one step, \"play\" (%s)", world_undo_label(w));
    CHECK(world_undo(w), "undo the play");
    world_set_writes(w, writes);
    world *fresh = world_new();
    world_load(fresh, pong, err, sizeof err);
    CHECK(compare(w, fresh, world_root(w), world_root(fresh)) == 0, "after Stop the world is as loaded");
    CHECK(!world_changed(w), "and has nothing to save");
    CHECK(world_redo(w) && world_has(w, banner, k.hidden) && bt->x != x0, "redo: the world as the game left it");
    world_free(fresh);

    // the console: an expression (its value), statements (on the world, n the node given), an error
    char out[2048];
    bool ok = code_eval(c, "rp_num(rp_node_at(w, \"/data/rules\"), \"win\") * 2", NODE_NONE, out, sizeof out);
    CHECK(ok && !strcmp(out, "14"), "console: an expression's value (%s)", out);
    ok = code_eval(c, "rp_set_num(n, \"transform.x\", 33); rp_set_num(n, \"transform.y\", -4);", ball, out, sizeof out);
    CHECK(ok && bt->x == 33 && bt->y == -4, "console: statements on n (the ball: %g, %g)", bt->x, bt->y);
    ok = code_eval(c, "rp_str(n, \"text[0]\")", world_at(w, "/objects/hud/help"), out, sizeof out);
    CHECK(ok && strstr(out, "W / S"), "console: a string (%s)", out);
    expect_begin();
    ok = code_eval(c, "nope(", NODE_NONE, out, sizeof out);
    expect_end();
    CHECK(!ok && strstr(out, "console:1"), "console: an error, with its place (%.60s)", out);
    world_free(w);

    // a crash stops one system, a compile error keeps the last code, a save compiles again
    char dir[1024], f[1200];
    const char *pref = SDL_GetPrefPath("replay2", "tests");
    SDL_snprintf(dir, sizeof dir, "%scode", pref ? pref : "./");
    SDL_free((void *)pref);
    rmtree(dir);
    const char *mk[] = { "", "/systems", "/systems/count", "/systems/boom", "/systems/typo", "/data" };
    for (int i = 0; i < 6; i++) { SDL_snprintf(f, sizeof f, "%s%s", dir, mk[i]); SDL_CreateDirectory(f); }
    SDL_snprintf(f, sizeof f, "%s/data/n.json5", dir); write_file(f, "0\n");
    SDL_snprintf(f, sizeof f, "%s/systems/count/system.c2", dir);
    write_file(f, "#import \"replay\"\nvoid tick(rp_world *w, double dt) { rp_node *d = rp_node_at(w, \"/data\"); rp_set_int(d, \"n\", rp_int(d, \"n\") + 1); }\n");
    SDL_snprintf(f, sizeof f, "%s/systems/boom/system.c2", dir);
    write_file(f, "#import \"replay\"\nint *nowhere;\nvoid tick(rp_world *w, double dt) { rp_set_int(rp_node_at(w, \"/data\"), \"boom\", 1); *nowhere = 1; }\n");
    SDL_snprintf(f, sizeof f, "%s/systems/typo/system.c2", dir);
    write_file(f, "#import \"replay\"\nvoid tick(rp_world *w, double dt) { rp_log(w, \"hi\") }\n");
    w = world_new();
    CHECK(world_load(w, dir, err, sizeof err), "a small world: %s", err);
    expect_begin();                       // (typo doesn't compile, boom crashes: on purpose)
    c = code_new(w);
    CHECK(code_count(c) == 3, "3 systems (%d)", code_count(c));
    const code_system *boom = code_find(c, "boom"), *typo = code_find(c, "typo");
    CHECK(typo && typo->state == SYS_ERROR && strstr(typo->message, "system.c2:2"), "a compile error, with its line: %s", typo ? typo->message : "?");
    CHECK(typo && strstr(typo->message, "systems/typo/system.c2") == typo->message, "the message's path is the world's: %.40s", typo ? typo->message : "?");
    for (int i = 0; i < 3; i++) code_tick(c, 1 / 60.0);
    boom = code_find(c, "boom");
    CHECK(boom && boom->state == SYS_CRASHED, "a crash stops that system: %s", boom ? boom->message : "?");
    CHECK(boom && strstr(boom->message, "system.c2:3"), "and says where: %s", boom ? boom->message : "?");
    CHECK(num_at(w, "/data", "n") == 3, "the others go on: n %g", num_at(w, "/data", "n"));
    CHECK(num_at(w, "/data", "boom") == 1, "rp_set_* before the crash happened (views are dropped): boom %g", num_at(w, "/data", "boom"));
    int errors = expect_end();
    CHECK(errors == 2, "the compile error and the crash were logged (%d)", errors);
    SDL_Delay(300);
    SDL_snprintf(f, sizeof f, "%s/systems/count/system.c2", dir);
    write_file(f, "#import \"replay\"\nvoid tick(rp_world *w, double dt) { rp_node *d = rp_node_at(w, \"/data\"); rp_set_int(d, \"n\", rp_int(d, \"n\") + 100); }\n");
    SDL_snprintf(f, sizeof f, "%s/systems/boom/system.c2", dir);
    write_file(f, "#import \"replay\"\nvoid tick(rp_world *w, double dt) { rp_set_int(rp_node_at(w, \"/data\"), \"fixed\", 1); }\n");
    CHECK(code_poll(c) == 2, "two saved systems compile again");
    code_tick(c, 1 / 60.0);
    CHECK(num_at(w, "/data", "n") == 103, "reloaded, on with the world as it was: n %g", num_at(w, "/data", "n"));
    boom = code_find(c, "boom");
    CHECK(boom && boom->state == SYS_OK && num_at(w, "/data", "fixed") == 1, "the crashed one runs again once it compiles");
    // the editor's unsaved text played in place of the file (code_set_text), the file again after (code_texts_clear)
    SDL_snprintf(f, sizeof f, "%s/systems/count/system.c2", dir);
    code_set_text(c, f, "#import \"replay\"\nvoid tick(rp_world *w, double dt) { rp_node *d = rp_node_at(w, \"/data\"); rp_set_int(d, \"n\", rp_int(d, \"n\") + 10000); }\n");
    CHECK(code_poll(c) == 1, "an unsaved text compiles");
    code_tick(c, 1 / 60.0);
    CHECK(num_at(w, "/data", "n") == 10103, "and runs, not its file: n %g", num_at(w, "/data", "n"));
    CHECK(code_texts_clear(c) == 1 && code_poll(c) == 1, "cleared: the file compiles again");
    code_tick(c, 1 / 60.0);
    CHECK(num_at(w, "/data", "n") == 10203, "the file's code again: n %g", num_at(w, "/data", "n"));
    {   // the node graph's check: a system's text compiles, a broken one doesn't (its error said)
        plugins_set_code(c);
        const char *good = "#import \"replay\"\nvoid tick(rp_world *w, double dt) { rp_log(w, \"hi\"); }\n", *bad = "#import \"replay\"\nvoid tick(rp_world *w, double dt) { rp_log(w, \"hi\") }\n";
        char e1[600], e2[600];
        SDL_strlcpy(e1, ed_code_check(f, good, (int)strlen(good)), sizeof e1);
        SDL_strlcpy(e2, ed_code_check(f, bad, (int)strlen(bad)), sizeof e2);
        CHECK(!e1[0] && e2[0], "a text checked: good \"%s\", broken \"%s\"", e1, e2);
        plugins_set_code(NULL);
    }
    code_free(c);
    // pulling: a file changed on disk goes into the world (the first pull only looks); an unsaved edit here is kept
    world_save(w, NULL, false);
    char what[512];
    CHECK(world_pull(w, false, what, sizeof what) == 0, "the first pull only looks");
    SDL_Delay(20);
    SDL_snprintf(f, sizeof f, "%s/data/m.json5", dir); write_file(f, "7\n");
    SDL_snprintf(f, sizeof f, "%s/data/n.json5", dir); write_file(f, "42\n");
    CHECK(world_pull(w, false, what, sizeof what) == 2 && num_at(w, "/data", "n") == 42 && num_at(w, "/data", "m") == 7, "changed and new files pulled: %s", what);
    CHECK(!world_save(w, NULL, false), "nothing to save after a pull");
    world_set_value(w, world_at(w, "/data"), world_kind(w, "n", false), &(value){ .kind = V_NUM, .n = 5 });
    SDL_Delay(20);
    write_file(f, "43\n");
    CHECK(world_pull(w, false, what, sizeof what) == 0 && num_at(w, "/data", "n") == 5, "an unsaved edit here is kept (n %g)", num_at(w, "/data", "n"));
    write_file(f, "44\n");
    CHECK(world_pull(w, true, what, sizeof what) == 1 && num_at(w, "/data", "n") == 44, "playing (force): the disk's wins (n %g)", num_at(w, "/data", "n"));
    SDL_snprintf(f, sizeof f, "%s/data/m.json5", dir); SDL_RemovePath(f);
    CHECK(world_pull(w, false, what, sizeof what) == 1 && !world_has(w, world_at(w, "/data"), world_kind(w, "m", false)), "a file gone: its component too");
    world_free(w);
    rmtree(dir);
    return SUITE_END();
}

// the replay checked in (editor/tests/pong.replay.json5): beside the executable's editor/tests/, or the current folder's
static bool find_test_file(const char *name, char *out, int cap) {
    const char *base = SDL_GetBasePath();
    SDL_PathInfo info;
    SDL_snprintf(out, cap, "%seditor/tests/%s", base ? base : "", name);
    if (SDL_GetPathInfo(out, &info)) return true;
    SDL_snprintf(out, cap, "editor/tests/%s", name);
    return SDL_GetPathInfo(out, &info);
}
static bool find_replay(char *out, int cap) { return find_test_file("pong.replay.json5", out, cap); }

int tests_time(const char *pongdir) {
    tests_start("time");
    const char *pong = pongdir;
    failed = passed = 0;
    char err[512];
    world *w = world_new();
    CHECK(world_load(w, pong, err, sizeof err), "loading %s: %s", pong, err);
    code *c = pong_code(w);
    timeline *t = tl_new(w, c);
    world_commit(w, "play");
    int depth = world_undo_depth(w);
    uint32_t writes = world_writes(w);
    tl_begin(t);
    CHECK(tl_active(t) && tl_now(t) == 0 && tl_snaps(t) == 1, "a session: tick 0, one snapshot");

    // a run with keys, its hashes noted at a few ticks
    struct { const char *key; int down, up; } keys[] = { { "w", 20, 70 }, { "s", 150, 260 }, { "w", 400, 420 }, { "space", 700, 702 } };
    const int at[] = { 0, 100, 237, 600, 900 };
    uint64_t h[5] = { 0 };
    for (int k = 0, a = 0; k <= 900; k++) {
        if (a < 5 && at[a] == k) h[a++] = world_hash(w);
        if (k == 900) break;
        for (int i = 0; i < 4; i++) {
            if (keys[i].down == k) tl_key(t, keys[i].key, true, 1);
            if (keys[i].up == k) tl_key(t, keys[i].key, false, 1);
        }
        tl_tick(t);
    }
    CHECK(tl_now(t) == 900 && tl_last(t) == 900, "900 ticks run (%lld)", (long long)tl_now(t));
    CHECK(tl_inputs(t) == 8, "8 keys logged (%d)", tl_inputs(t));
    CHECK(tl_snaps(t) == 31, "a snapshot every 30 ticks: %d", tl_snaps(t));
    CHECK(h[1] != h[0] && h[2] != h[1], "the world changes as it plays");

    // seeking: the world as it was, back and forth, from snapshots and the logged keys
    const int order[] = { 237, 100, 900, 0, 600, 237, 900 };
    for (int i = 0; i < 7; i++) {
        tl_seek(t, order[i]);
        int a = 0;
        while (at[a] != order[i]) a++;
        CHECK(tl_now(t) == order[i] && world_hash(w) == h[a], "seek to %d: the same world as when it was played", order[i]);
    }
    CHECK(tl_last(t) == 900 && tl_inputs(t) == 8, "seeking keeps the session (last %lld, %d keys)", (long long)tl_last(t), tl_inputs(t));

    // a replay file: the keys and the hash; run in another world, the same hash
    char file[1100];
    const char *pref = SDL_GetPrefPath("replay2", "tests");
    SDL_snprintf(file, sizeof file, "%spong.replay.json5", pref ? pref : "./");
    SDL_free((void *)pref);
    CHECK(tl_save(t, file, "pong"), "the replay saved: %s", file);
    world *w2 = world_new();
    world_load(w2, pong, err, sizeof err);
    code *c2 = pong_code(w2);
    timeline *t2 = tl_new(w2, c2);
    world_commit(w2, "play");
    uint64_t want = 0, got = 0;
    CHECK(tl_replay(t2, file, &want, &got, err, sizeof err), "replaying: %s", err);
    CHECK(want == h[4] && got == h[4], "replayed in another world: bit-exact (%016llx, %016llx, %016llx)", (unsigned long long)want, (unsigned long long)got, (unsigned long long)h[4]);
    tl_free(t2); world_free(w2);
    pong_code(w);
    SDL_RemovePath(file);

    // the checked-in replay (recorded by `replay2 --headless ... --record editor/tests/pong.replay.json5`): the same
    // hash on this machine as where it was recorded
    char checked[1100];
    if (find_replay(checked, sizeof checked)) {
        world *w3 = world_new();
        world_load(w3, pong, err, sizeof err);
        code *c3 = pong_code(w3);
        timeline *t3 = tl_new(w3, c3);
        world_commit(w3, "play");
        CHECK(tl_replay(t3, checked, &want, &got, err, sizeof err) && want == got, "%s: hash %016llx, expected %016llx", checked, (unsigned long long)got, (unsigned long long)want);
        tl_free(t3); world_free(w3);
        pong_code(w);
    } else tests_note("  (editor/tests/pong.replay.json5 not found: skipped)");

    // a branch: back to 300, a key, on: what came after 300 is gone
    tl_seek(t, 300);
    tl_key(t, "s", true, 1);
    for (int i = 0; i < 10; i++) tl_tick(t);
    CHECK(tl_now(t) == 310 && tl_last(t) == 310, "a new branch from 300: last %lld", (long long)tl_last(t));
    CHECK(tl_inputs(t) == 5, "the keys after 300 dropped, the new one kept: %d", tl_inputs(t));
    CHECK(tl_snaps(t) == 11, "and the snapshots after 300: %d", tl_snaps(t));

    // the journal: a write from outside the ticks (the editor, a file pulled) logged at its tick; seeks and replays
    // apply it again there, so the world after it is the same
    world_set_f(w, world_at(w, "/objects/left"), world_kind(w, "transform", false), "y", 77);
    for (int i = 0; i < 50; i++) tl_tick(t);
    uint64_t hj = world_hash(w);
    CHECK(tl_journal(t) == 1, "one outside write journaled (%d)", tl_journal(t));
    tl_seek(t, 300); tl_seek(t, 360);
    CHECK(tl_now(t) == 360 && world_hash(w) == hj, "seek back and forth past it: the same world (%016llx, %016llx)", (unsigned long long)world_hash(w), (unsigned long long)hj);
    {
        char jf[1100];
        const char *jp = SDL_GetPrefPath("replay2", "tests");
        SDL_snprintf(jf, sizeof jf, "%sjournal.replay.json5", jp ? jp : "./");
        SDL_free((void *)jp);
        CHECK(tl_save(t, jf, "pong"), "a replay with a journal saved");
        world *wj = world_new();
        world_load(wj, pong, err, sizeof err);
        code *cj = pong_code(wj);
        timeline *tj = tl_new(wj, cj);
        world_commit(wj, "play");
        uint64_t jw = 0, jg = 0;
        CHECK(tl_replay(tj, jf, &jw, &jg, err, sizeof err) && jw == hj && jg == hj, "replayed with its journal: the same world (%016llx, %016llx)", (unsigned long long)jg, (unsigned long long)hj);
        tl_free(tj); world_free(wj);
        pong_code(w);
        SDL_RemovePath(jf);
    }

    // Stop: a session that seeked and branched is still one undo step back to the world as loaded
    CHECK(world_undo_depth(w) > depth, "the session recorded");
    tl_end(t);
    world_undo(w);
    world_set_writes(w, writes);
    world *fresh = world_new();
    world_load(fresh, pong, err, sizeof err);
    CHECK(compare(w, fresh, world_root(w), world_root(fresh)) == 0 && world_hash(w) == h[0], "after Stop the world is as loaded");
    world_free(fresh);
    tl_free(t);
    world_free(w);
    return SUITE_END();
}

static int alive_nodes(world *w, node_h n) { int c = 1; for (node_h k = world_first(w, n); k.idx; k = world_next(w, k)) c += alive_nodes(w, k); return c; }

// a game folder beside pong's (games/LCD next to games/Pong)
static void sibling(const char *pong, const char *name, char *out, int cap) {
    SDL_strlcpy(out, pong, cap);
    char *slash = strrchr(out, '/'), *bs = strrchr(out, '\\');
    if (bs > slash) slash = bs;
    if (slash) slash[1] = 0; else out[0] = 0;
    SDL_strlcat(out, name, cap);
}

int tests_games(const char *pong) {
    tests_start("games");
    failed = passed = 0;
    char err[512], dir[1024];

    // nodes made and removed, undone and redone, saved
    world *w = world_new();
    kinds k = components_kinds(w);
    world_commit(w, "spawn");
    node_h c = world_spawn(w, "/a/b/c");
    world_spawn(w, "/a/b2");
    CHECK(c.idx && world_at(w, "/a/b/c").idx == c.idx && alive_nodes(w, world_root(w)) == 5, "spawn: /a/b/c and /a/b2 (%d nodes)", alive_nodes(w, world_root(w)));
    world_attach(w, c, k.transform);
    world_set_f(w, c, k.transform, "x", 7);
    world_commit(w, "remove");
    world_remove(w, world_at(w, "/a/b"));
    CHECK(!world_at(w, "/a/b").idx && !world_alive(w, c) && world_at(w, "/a/b2").idx, "remove: /a/b and /a/b/c gone, /a/b2 kept");
    CHECK(world_undo(w) && world_alive(w, c), "undo: back");
    const c_transform *ct = world_get(w, c, k.transform);
    CHECK(ct && ct->x == 7, "with its components");
    node_h a = world_at(w, "/a");
    CHECK(!strcmp(world_name(w, world_first(w, a)), "b") && !strcmp(world_name(w, world_next(w, world_first(w, a))), "b2"), "and at its place: b before b2");
    CHECK(world_redo(w) && !world_at(w, "/a/b").idx, "redo: gone again");
    CHECK(world_undo(w) && world_undo(w) && !world_at(w, "/a").idx, "undo the spawn: no /a");
    world_free(w);

    {   // the ports of Replay's script games: each loads, its systems compile, 400 ticks with keys run with no crash
        const char *ports[] = { "Arkanoid", "Orbitbreak", "Flocking", "Blocks", "Starfall", "Mochi", "Spin3d", "Meadow3d", "Scene", "Fairyland", "Tutorial", "Hop", "Deepisle", "Fire3d", "Lod3d", "Impostors3d" };
        for (size_t i = 0; i < SDL_arraysize(ports); i++) {
            sibling(pong, ports[i], dir, sizeof dir);
            world *pw = world_new();
            bool loaded = world_load(pw, dir, err, sizeof err);
            code *pc = loaded ? code_new(pw) : NULL;
            bool ok = pc && code_count(pc) > 0;
            for (int k = 0; pc && k < code_count(pc); k++) ok &= code_at(pc, k)->state == SYS_OK;
            if (pc) {
                code_saves(pc, SDL_GetPrefPath("replay2", "tests"));   // (Mochi saves: not in the player's folder)
                timeline *pt = tl_new(pw, pc);
                world_commit(pw, "play");
                tl_begin(pt);
                static const char *keys[] = { "space", "right", "left", "up", "1", "mouse left" };
                for (int tick = 0; tick < 400; tick++) {
                    if (tick % 50 == 10) tl_key(pt, keys[(tick / 50) % 6], true, 1);
                    if (tick % 50 == 30) tl_key(pt, keys[(tick / 50) % 6], false, 1);
                    if (tick == 5) tl_key(pt, "mouse@40,20", true, 1);
                    tl_tick(pt);
                }
                for (int k = 0; k < code_count(pc); k++) ok &= code_at(pc, k)->state == SYS_OK;
                tl_end(pt); tl_free(pt);
                code_saves(pc, NULL);
                code_free(pc);
            }
            CHECK(loaded && ok, "%s: loads, compiles, plays 400 ticks (%s)", ports[i], loaded ? "" : err);
            world_free(pw);
        }
    }

    {   // a game's own typed kinds (world_register, rp_component, config/kinds.json5): its value components moved to
        // the fields; the same fields again: nothing; 64-bit numbers, node paths, more than 16 fields
        world *tw = world_new();
        int hk = world_kind(tw, "hp", true);
        node_h a = world_spawn(tw, "/objects/a"), b = world_spawn(tw, "/objects/b");
        value va; value_parse("{ now: 3, max: 5, name: \"orc\", boss: \"/objects/b\", hits: 9007199254740, t: 0.123456789012, extra: 1 }", &va, NULL, 0);
        world_attach(tw, a, hk); world_set_value(tw, a, hk, &va); value_free(&va);
        world_attach(tw, b, hk);
        value vb = value_obj(); value_set(&vb, "now", value_num(7)); world_set_value(tw, b, hk, &vb); value_free(&vb);
        world_snap *before = world_snapshot(tw);
        schema sc;
        char e[256];
        bool parsed = world_schema_parse("hp", "now:i32=1 max:i32=10 name:str=none boss:node hits:i64 t:f64 tint:rgba=#ff8000ff on:bool=true", &sc, e, sizeof e);
        CHECK(parsed && sc.nfields == 8 && sc.fields[4].type == F_I64 && sc.fields[4].offset % 8 == 0, "fields from text: %d (%s)", sc.nfields, e);
        world_register(tw, &sc);
        uint32_t ep = world_schema_epoch(tw);
        const schema *got = world_schema(tw, hk);
        value ta = world_to_value(tw, a, hk), tb = world_to_value(tw, b, hk);
        const value *hits = value_get(&ta, "hits"), *tt = value_get(&ta, "t"), *boss = value_get(&ta, "boss");
        CHECK(got && got->nfields == 8 && value_get(&ta, "now")->n == 3 && hits && hits->n == 9007199254740.0 && tt && tt->n == 0.123456789012 && boss && !strcmp(boss->s, "/objects/b") && !value_get(&ta, "extra"),
              "typed now: the values moved to the fields (64-bit kept exactly), what didn't fit left out");
        CHECK(value_get(&tb, "now")->n == 7 && !value_get(&tb, "max"), "and the other: its own, the rest the defaults (not written)");
        value_free(&ta); value_free(&tb);
        world_register(tw, &sc);
        CHECK(world_schema_epoch(tw) == ep, "the same fields again: nothing changes");
        world_restore(tw, before);         // (a snapshot from before: its hp rows of the old kind skipped)
        world_snap_free(before);
        CHECK(world_schema(tw, hk) && world_has(tw, a, hk), "an older snapshot restored: the typed kind kept");
        char spec[1200] = "";
        for (int i = 0; i < 20; i++) { char f[32]; SDL_snprintf(f, sizeof f, "f%d:f32=%d ", i, i); SDL_strlcat(spec, f, sizeof spec); }
        schema big;
        CHECK(world_schema_parse("big", spec, &big, e, sizeof e) && big.nfields == 20, "20 fields (more than 16): %d (%s)", big.nfields, e);
        world_register(tw, &big);
        node_h c = world_spawn(tw, "/objects/c");
        int bk = world_kind(tw, "big", false);
        world_attach(tw, c, bk);
        value bv = world_to_value(tw, c, bk);
        world_set_f(tw, c, bk, "f19", 42);
        value bv2 = world_to_value(tw, c, bk);
        CHECK(bv.kind == V_OBJ && bv.count == 0 && value_get(&bv2, "f19") && value_get(&bv2, "f19")->n == 42, "its 20th field written and read");
        value_free(&bv); value_free(&bv2);
        world_free(tw);
    }

    {   // pictures (image.h): written in every kind and read back; the lossless ones exact, JPEG and PUG close
        enum { IW = 37, IH = 23 };
        uint8_t *src = malloc(IW * IH * 4);
        for (int i = 0; i < IW * IH; i++) { src[i * 4] = (uint8_t)(i * 7); src[i * 4 + 1] = (uint8_t)(i * 3); src[i * 4 + 2] = (uint8_t)(255 - i); src[i * 4 + 3] = (uint8_t)(i % 5 ? 255 : 128); }
        const char *kinds[] = { "png", "qoi", "bmp", "tga", "jpg", "pug" };
        for (int k = 0; k < 6; k++) {
            size_t n = 0;
            unsigned char *bytes = image_encode(kinds[k], src, IW, IH, 0, 95, &n);
            int w = 0, h = 0;
            unsigned char *back = bytes ? image_decode(bytes, (int)n, &w, &h) : NULL;
            long err = 0, aerr = 0;
            for (int i = 0; back && i < IW * IH * 4; i++) { if (i % 4 == 3) aerr += abs(back[i] - src[i]); else err += abs(back[i] - src[i]); }
            bool exact = k < 4, ok = back && w == IW && h == IH && (exact ? err == 0 && aerr == 0 : err / (IW * IH * 3) < 12 && (k == 4 || aerr == 0));
            CHECK(ok, "%s: %zu bytes, read back %dx%d (mean error %.2f, alpha %ld)", kinds[k], n, w, h, back ? (double)err / (IW * IH * 3) : -1.0, aerr);
            image_release(back); free(bytes);
        }
        int nz = 0, nr = 0;
        unsigned char *z = image_deflate(src, IW * IH * 4, &nz), *r = z ? image_inflate(z, nz, &nr) : NULL;
        CHECK(r && nr == IW * IH * 4 && !memcmp(r, src, (size_t)nr), "deflate and inflate: the same bytes (%d -> %d)", IW * IH * 4, nz);
        free(z); free(r); free(src);
        static const unsigned char webp[] = { 'R','I','F','F',0x1a,0,0,0,'W','E','B','P','V','P','8','L',0x0d,0,0,0,0x2f,0,0,0,0x10,0x07,0x10,0x11,0x11,0x88,0x88,0xfe,0x07,0 };
        int ww = 0, wh = 0;
        unsigned char *wp = image_decode(webp, (int)sizeof webp, &ww, &wh);   // (a 1x1 lossless WebP: the decoder's way)
        CHECK(wp && ww == 1 && wh == 1, "a WebP read (%dx%d)", ww, wh);
        image_release(wp);
    }

    {   // games' pictures (thumbs.h): RGB332 a pixel, base62 text, replay.ini's [thumbnails]: kept, read back, replaced
        uint8_t bytes[5] = { 0, 255, 1, 128, 7 }, back[8];
        char b62[16];
        int n62 = thumbs_base62(bytes, 5, b62, sizeof b62);
        CHECK(n62 == 8 && thumbs_unbase62(b62, back, sizeof back) == 5 && !memcmp(back, bytes, 5), "base62: 5 bytes as %d digits and back (%s)", n62, b62);
        uint8_t c[4];
        thumbs_rgb332_rgba(thumbs_rgb332(255, 0, 255), c);
        CHECK(c[0] == 255 && c[1] == 0 && c[2] == 255 && thumbs_rgb332(18, 20, 28) == thumbs_rgb332(18, 20, 28), "RGB332: magenta stays magenta");
        char ini[1100];
        const char *tp = SDL_GetPrefPath("replay2", "tests");
        SDL_snprintf(ini, sizeof ini, "%sthumbs.ini", tp ? tp : "./");
        SDL_free((void *)tp);
        SDL_SaveFile(ini, "[recent]\n1 = /a\n\n[theme]\nx = 1\n", 30);
        int vw = 200, vh = 120;           // (a view: a bar above and below, a red game with a blue middle)
        uint8_t *view = calloc((size_t)vw * vh, 4);
        for (int y = 0; y < vh; y++) for (int x = 0; x < vw; x++) {
            uint8_t *p = view + ((size_t)y * vw + x) * 4;
            bool game = y >= 10 && y < 110, mid = game && x > 80 && x < 120 && y > 40 && y < 80;
            p[0] = game ? (mid ? 0 : 255) : 9; p[1] = game ? 0 : 9; p[2] = game ? (mid ? 255 : 0) : 9; p[3] = 255;
        }
        bool kept = thumbs_take(ini, "/games/red", view, vw, vh);
        uint8_t *px = malloc(THUMB_SIZE * THUMB_SIZE * 4);
        bool got = thumbs_get(ini, "/games/red/", px);
        const uint8_t *center = px + ((THUMB_SIZE / 2) * THUMB_SIZE + THUMB_SIZE / 2) * 4, *corner = px;
        CHECK(kept && got && center[2] == 255 && center[0] == 0 && corner[0] == 255 && corner[2] == 0, "a picture kept and read back: the bars left out, its middle blue, its corner red");
        thumbs_take(ini, "/games/red", view, vw, vh);   // (again: replaced, not added)
        char *text = SDL_LoadFile(ini, NULL);
        int lines = 0;
        for (const char *q = text ? strstr(text, "/games/red = ") : NULL; q; q = strstr(q + 1, "/games/red = ")) lines++;
        CHECK(text && lines == 1 && strstr(text, "[recent]\n1 = /a") && strstr(text, "[theme]\nx = 1"), "taken again: one line, the other sections kept");
        const char *recent[1] = { "1 = /b" };
        ini_write(ini, "recent", recent, 1);   // (another section written: the long line kept whole)
        CHECK(thumbs_get(ini, "/games/red", px), "another section written: the picture's long line kept whole");
        SDL_free(text); free(px); free(view);
        SDL_RemovePath(ini);
    }

    {   // a file's comments kept (value_patch): a changed value put in, the rest of the text as it was
        const char *old = "// the paddle\n{\n  speed: 300, // px a second\n  /* keys */ keys: ['w', 's'],\n  size: { w: 10, h: 60 },\n}\n";
        value now;
        value_parse(old, &now, NULL, 0);
        char *same = value_patch(old, &now);
        CHECK(same && !strcmp(same, old), "value_patch: the same value, the same text");
        free(same);
        value_get(&now, "speed")->n = 420;
        value_get(value_get(&now, "size"), "h")->n = 80;
        char *p = value_patch(old, &now);
        CHECK(p && !strcmp(p, "// the paddle\n{\n  speed: 420, // px a second\n  /* keys */ keys: ['w', 's'],\n  size: { w: 10, h: 80 },\n}\n"), "value_patch: two values changed, comments kept (%s)", p ? p : "null");
        free(p);
        value_set(&now, "extra", value_num(1));
        p = value_patch(old, &now);
        CHECK(!p, "value_patch: a key added: canonical text instead");
        free(p);
        value_free(&now);
    }

    {   // dialogs (dialog.h): Fairyland's fairy.dialog, a talk run through: a choice, the next talk's start, topics asked about
        sibling(pong, "Fairyland", dir, sizeof dir);
        char file[1200];
        SDL_snprintf(file, sizeof file, "%s/assets/fairy.dialog", dir);
        char *text = SDL_LoadFile(file, NULL);
        dialog d;
        bool parsed = text && dialog_parse(&d, text);
        CHECK(parsed && !d.err[0], "dialog: fairy.dialog parsed (%s)", parsed ? d.err : "no file");
        if (parsed) {
            value st = value_obj();
            dialog_begin(&d, &st);
            char shown[512], ch[8][160];
            for (int i = 0; i < 100; i++) dialog_update(&d, &st, 0.1, 40);
            dialog_typed(&d, &st, shown, sizeof shown);
            CHECK(!strcmp(shown, "Hi! Welcome to Fairyland! Is this your first visit?") && dialog_choices(&d, &st, ch, 8) == 2 && !strcmp(ch[1], "No, I've been here before"), "line 0 typed out, its two choices (%s)", shown);
            value_set(&st, "pick", value_num(2));
            CHECK(dialog_advance(&d, &st) && value_get(&st, "at")->n == 4, "the second picked: line 4");
            dialog_finish(&d, &st);
            CHECK(!dialog_advance(&d, &st) && value_get(&st, "start")->n == 5, "past a --: the talk ends, the next starts at 5");
            value_set(value_get(&st, "known"), "bananas", value_bool(true));
            dialog_begin(&d, &st);
            dialog_finish(&d, &st);
            value_set(&st, "pick", value_num(1));
            dialog_advance(&d, &st); dialog_finish(&d, &st);   // (Yes -> 10 Great! :grin:)
            CHECK(!strcmp(value_get(&st, "emote")->s, "grin"), "an emote: grin");
            CHECK(dialog_advance(&d, &st) && !strcmp(value_get(&st, "at")->s, "?") && dialog_choices(&d, &st, ch, 8) == 2 && !strcmp(ch[0], "Tell me more about bananas"),
                  "the end, a topic known: the questions (%s)", ch[0]);
            value_set(&st, "pick", value_num(1));
            dialog_advance(&d, &st);
            for (int i = 0; i < 400; i++) dialog_update(&d, &st, 0.05, 40);
            dialog_typed(&d, &st, shown, sizeof shown);
            CHECK(!strcmp(shown, "I once landed in an island full of bananas... Got sick of them! "), "its answer typed, a wait on the way (%s)", shown);
            value_free(&st);
            dialog_free(&d);
        }
        SDL_free(text);
    }

    {   // generators (gen.h): the same seed, the same level; a dungeon's rooms on its floor; an island's edge water
        value st = value_obj(), a, b;
        value_set(&st, "seed", value_num(5)); value_set(&st, "w", value_num(44)); value_set(&st, "h", value_num(30));
        bool ok = gen_dungeon(&st, &a) && gen_dungeon(&st, &b);
        CHECK(ok && value_equal(&a, &b), "dungeon: the same seed, the same level");
        const value *rooms = ok ? value_get(&a, "rooms") : NULL, *rows = ok ? value_get(&value_get(&a, "layers")->items[0], "rows") : NULL;
        CHECK(rooms && rooms->count >= 3 && rows && rows->count == 30 && strlen(rows->items[0].s) == 88, "dungeon: %d rooms, 30 rows of 44 cells", rooms ? rooms->count : 0);
        if (rooms && rows) {
            int cx = (int)value_get(&rooms->items[0], "cx")->n, cy = (int)value_get(&rooms->items[0], "cy")->n;
            CHECK(!strncmp(rows->items[cy].s + cx * 2, "16", 2), "a room's middle: its floor (stone: 22, 0x16)");
        }
        value_free(&a); value_free(&b);
        value_set(&st, "w", value_num(64)); value_set(&st, "h", value_num(44));
        ok = gen_terrain(&st, &a);
        rows = ok ? value_get(&value_get(&a, "layers")->items[0], "rows") : NULL;
        int t = rows ? (int)strtol((char[3]){ rows->items[0].s[0], rows->items[0].s[1], 0 }, NULL, 16) : -1;
        CHECK(ok && rows && rows->count == 44 && t >= 64 && t <= 110, "terrain: an island, water (a shore tile) at its edge (%d)", t);
        value_free(&a); value_free(&st);
    }

    // lcd: pictures from an atlas, its systems, keys
    sibling(pong, "LCD", dir, sizeof dir);
    w = world_new();
    CHECK(world_load(w, dir, err, sizeof err), "loading %s: %s", dir, err);
    {   // the editor's: found, not compiled, until needed
        code *lz = code_new_lazy(w);
        int n = code_count(lz), waiting = code_pending(lz);
        CHECK(n > 0 && waiting == n && !code_at(lz, 0)->compiles, "lazy: %d systems found, none compiled (%d wait)", n, waiting);
        char name[64];
        SDL_strlcpy(name, code_at(lz, 0)->name, sizeof name);
        CHECK(code_compile_one(lz, name) && code_pending(lz) == n - 1 && !code_compile_one(lz, name), "one compiled when asked for (%s), once", name);
        CHECK(code_compile(lz, -1) == n - 1 && !code_pending(lz), "then the rest");
        bool ok = true;
        for (int i = 0; i < n; i++) ok &= code_at(lz, i)->state == SYS_OK;
        CHECK(ok, "all of them compile");
        code_free(lz);
    }
    code *cl = code_new(w);
    for (int i = 0; i < code_count(cl); i++) CHECK(code_at(cl, i)->state == SYS_OK, "lcd's %s compiles: %s", code_at(cl, i)->name, code_at(cl, i)->message);
    timeline *t = tl_new(w, cl);
    world_commit(w, "play");
    uint32_t writes = world_writes(w);
    tl_begin(t);
    tl_key(t, "a", true, 1); tl_key(t, "a", false, 1);
    tl_tick(t);
    node_h g = world_at(w, "/data/game");
    int state = world_kind(w, "state", false);
    const value *st = world_get_value(w, g, state);
    CHECK(st && value_get(st, "man") && value_get(st, "man")->n == 1, "A: the worker steps left");
    node_h man1 = world_at(w, "/objects/lcd/man1"), man2 = world_at(w, "/objects/lcd/man2");
    CHECK(!world_has(w, man1, k.hidden) && world_has(w, man2, k.hidden), "its segment lit, the others not");
    for (int i = 0; i < 60 * 20; i++) tl_tick(t);
    st = world_get_value(w, g, state);
    double beats = value_get(st, "beats") ? value_get(st, "beats")->n : 0;
    double misses = value_get(st, "misses") ? value_get(st, "misses")->n : 0;
    CHECK(beats > 20 && misses >= 1, "20 s: %g beats, %g misses (nobody plays)", beats, misses);
    world_undo(w);
    world_set_writes(w, writes);
    world *fresh = world_new();
    world_load(fresh, dir, err, sizeof err);
    CHECK(compare(w, fresh, world_root(w), world_root(fresh)) == 0, "Stop: lcd as loaded");
    world_free(fresh);
    tl_free(t); code_free(cl); world_free(w);

    // asteroids: nodes made and removed by systems, as it plays; seeking through them; Stop
    sibling(pong, "Asteroids", dir, sizeof dir);
    w = world_new();
    CHECK(world_load(w, dir, err, sizeof err), "loading %s: %s", dir, err);
    code *ca = code_new(w);
    for (int i = 0; i < code_count(ca); i++) CHECK(code_at(ca, i)->state == SYS_OK, "asteroids' %s compiles: %s", code_at(ca, i)->name, code_at(ca, i)->message);
    t = tl_new(w, ca);
    world_commit(w, "play");
    int depth = world_undo_depth(w);
    writes = world_writes(w);
    tl_begin(t);
    const int at[] = { 0, 450, 1201, 2400 };
    uint64_t h[4] = { 0 };
    int most = 0;
    for (int tick = 0, i = 0; tick <= 2400; tick++) {
        if (i < 4 && at[i] == tick) h[i++] = world_hash(w);
        if (tick == 2400) break;
        if (tick == 30) tl_key(t, "w", true, 1);
        if (tick == 75) tl_key(t, "w", false, 1);
        if (tick == 90) tl_key(t, "space", true, 1);
        if (tick == 400) tl_key(t, "space", false, 1);
        if (tick == 100) tl_key(t, "d", true, 1);
        if (tick == 130) tl_key(t, "d", false, 1);
        tl_tick(t);
        int n = alive_nodes(w, world_root(w));
        if (n > most) most = n;
    }
    node_h sd = world_at(w, "/data/state");
    const value *sparks = world_get_value(w, sd, world_kind(w, "sparks", false)), *rocks = world_get_value(w, sd, world_kind(w, "rocks", false));
    const value *round = world_get_value(w, sd, world_kind(w, "round", false));
    node_h ship1 = world_at(w, "/objects/ship1");
    const value *sh1 = world_get_value(w, ship1, world_kind(w, "ship", false));
    CHECK(rocks && rocks->n > 3, "rocks made: %g", rocks ? rocks->n : 0);
    CHECK(sparks && sparks->n > 10, "sparks made: %g", sparks ? sparks->n : 0);
    CHECK(sh1 && value_get(sh1, "shots") && value_get(sh1, "shots")->n > 3, "space fired: %g shots", sh1 && value_get(sh1, "shots") ? value_get(sh1, "shots")->n : 0);
    CHECK(round && round->n >= 1, "round %g", round ? round->n : 0);
    int now = alive_nodes(w, world_root(w));
    CHECK(most > 60 && now < most + 1, "nodes come and go: at most %d, %d now", most, now);
    const int order[] = { 1201, 450, 2400, 0, 1201, 2400 };
    for (int i = 0; i < 6; i++) {
        tl_seek(t, order[i]);
        int a = 0;
        while (at[a] != order[i]) a++;
        CHECK(world_hash(w) == h[a], "asteroids, seek to %d: the same world (nodes made and removed since)", order[i]);
    }
    CHECK(world_undo_depth(w) > depth, "recorded");
    char checked[1100];                   // the replay checked in (recorded on Linux): the same here
    if (find_test_file("asteroids.replay.json5", checked, sizeof checked)) {
        world *w2 = world_new();
        world_load(w2, dir, err, sizeof err);
        code_set_world(ca, w2);
        timeline *t2 = tl_new(w2, ca);
        world_commit(w2, "play");
        uint64_t want = 0, got = 0;
        CHECK(tl_replay(t2, checked, &want, &got, err, sizeof err) && want == got, "%s: hash %016llx, expected %016llx", checked, (unsigned long long)got, (unsigned long long)want);
        tl_free(t2); world_free(w2);
        code_set_world(ca, w);
    } else tests_note("  (editor/tests/asteroids.replay.json5 not found: skipped)");
    tl_end(t);
    world_undo(w);
    world_set_writes(w, writes);
    fresh = world_new();
    world_load(fresh, dir, err, sizeof err);
    CHECK(compare(w, fresh, world_root(w), world_root(fresh)) == 0 && alive_nodes(w, world_root(w)) == alive_nodes(fresh, world_root(fresh)),
          "Stop: asteroids as loaded, every node made by the game gone");
    world_free(fresh);
    tl_free(t); code_free(ca); world_free(w);
    return SUITE_END();
}

world *tests_scene(void) {
    world *w = world_new();
    kinds k = components_kinds(w);
    struct { const char *path; float x, y, r, wd, h; bool circle, fill; uint8_t c[4]; } items[] = {
        { "/a", -150, -80, 0.3f, 120, 60, false, true, { 235, 87, 87, 255 } },
        { "/b", 120, 40, 0, 70, 0, true, true, { 39, 174, 96, 255 } },
        { "/c", 0, 150, -0.6f, 200, 30, false, true, { 47, 128, 237, 255 } },
        { "/d", 180, -150, 0, 40, 0, true, true, { 242, 201, 76, 255 } },
    };
    for (int i = 0; i < 4; i++) {
        node_h n = world_child(w, world_root(w), items[i].path + 1, true);
        c_transform *t = world_add(w, n, k.transform); t->x = items[i].x; t->y = items[i].y; t->r = items[i].r;
        c_color *c = world_add(w, n, k.color); memcpy(c, items[i].c, 4);
        if (items[i].circle) { c_circle *ci = world_add(w, n, k.circle); ci->r = items[i].wd; ci->fill = true; ci->n = 40; }
        else { c_rect *r = world_add(w, n, k.rect); r->w = items[i].wd; r->h = items[i].h; r->fill = true; }
    }
    node_h e = world_child(w, world_root(w), "e", true);   // an image: /test.png (the test puts it in its assets), square pixels
    c_transform *t = world_add(w, e, k.transform); t->x = -60; t->y = 70; t->sx = t->sy = 1;
    c_image *im = world_add(w, e, k.image);
    im->value = world_intern(w, "/test.png"); im->w = 64; im->h = 64; im->smooth = false; im->color[3] = 200;
    // blends (a node's `blend`, its subtree's too): added over /a, multiplied over /c, screened over the image
    struct { const char *path, *blend; float x, y, wd, h; uint8_t c[4]; } bl[] = {
        { "f", "add", -120, -70, 90, 50, { 120, 100, 40, 255 } },
        { "g", "multiply", 20, 140, 90, 70, { 255, 160, 60, 200 } },
        { "h", "screen", -40, 80, 60, 60, { 60, 90, 200, 180 } },
    };
    int kb = world_kind(w, "blend", true);
    for (int i = 0; i < 3; i++) {
        node_h n = world_child(w, world_root(w), bl[i].path, true);
        c_transform *tt = world_add(w, n, k.transform); tt->x = bl[i].x; tt->y = bl[i].y; tt->sx = tt->sy = 1;
        c_color *c = world_add(w, n, k.color); memcpy(c, bl[i].c, 4);
        c_rect *r = world_add(w, n, k.rect); r->w = bl[i].wd; r->h = bl[i].h; r->fill = true;
        world_attach(w, n, kb);
        value v = value_str(bl[i].blend);
        world_set_value(w, n, kb, &v);
        value_free(&v);
    }
    // a view (view2d): /a and what's around it, twice as big, in a 70 x 50 picture at the top right
    node_h vn = world_child(w, world_root(w), "mini", true);
    c_transform *vt = world_add(w, vn, k.transform); vt->x = 80; vt->y = -150; vt->sx = vt->sy = 1;
    int kv = world_kind(w, "view2d", true);
    world_attach(w, vn, kv);
    value vv = { 0 };
    char err[128];
    value_parse("{ w: 70, h: 50, x: -150, y: -80, zoom: 2, clear: [40, 40, 60, 255] }", &vv, err, sizeof err);
    world_set_value(w, vn, kv, &vv);
    value_free(&vv);
    return w;
}

// ---- 3D -----------------------------------------------------------------------------------------------------

int tests_3d(const char *pong) {
    tests_start("3d");
    int passed = 0, failed = 0;
    char err[512], dir[1024];
    // the built-in shapes: 1 m across, centred (the plane: on the ground)
    const char *shapes[] = { "cube", "sphere", "cylinder", "cone", "capsule", "torus", "triangle", "plane" };
    for (int i = 0; i < 8; i++) {
        mesh_data m;
        bool ok = mesh_builtin(shapes[i], &m);
        bool idx_ok = ok && m.ni % 3 == 0 && m.ni > 0;
        for (int k = 0; idx_ok && k < m.ni; k++) idx_ok = m.i[k] < (uint32_t)m.nv;
        float ext = ok ? SDL_max(SDL_max(m.hi[0] - m.lo[0], m.hi[1] - m.lo[1]), m.hi[2] - m.lo[2]) : 0;
        CHECK(idx_ok && SDL_fabsf(ext - 1) < 0.02f && SDL_fabsf(m.lo[0] + m.hi[0]) < 0.02f, "shape %s: %d triangles, %.2f m at most", shapes[i], ok ? m.ni / 3 : 0, ext);
        mesh_data_free(&m);
    }
    mesh_data m;
    CHECK(!mesh_builtin("teapot", &m), "no shape \"teapot\"");
    // OBJ: a quad (2 triangles), negative indices, no normals (flat ones made), uvs flipped; then broken ones
    const char *obj = "# a square and a triangle\nv 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvt 0 0\nvt 1 1\n"
                      "f 1/1 2/1 3/2 4/2\nv 0 0 1\nf -1 -4 -5\n";
    bool ok = mesh_obj(obj, &m, err, sizeof err);
    CHECK(ok && m.ni == 9 && m.nv == 7, "OBJ: a quad and a triangle: %d triangles, %d vertices", ok ? m.ni / 3 : 0, m.nv);
    CHECK(ok && SDL_fabsf(m.v[0].n[2] - 1) < 1e-5f && SDL_fabsf(m.v[0].uv[1] - 1) < 1e-5f && SDL_fabsf(m.v[2].uv[1]) < 1e-5f,
          "OBJ: flat normals (+z), v flipped");
    CHECK(ok && m.hi[2] == 1 && m.lo[0] == 0, "OBJ: its bounds");
    mesh_data_free(&m);
    CHECK(!mesh_obj("v 0 0 0\nf 1 2 3\n", &m, err, sizeof err) && strstr(err, "line 2"), "OBJ: a face past its vertices: %s", err);
    CHECK(!mesh_obj("# nothing\n", &m, err, sizeof err), "OBJ: no faces: %s", err);
    char obj_path[1100];                  // the viewer's model: an OBJ with normals and uvs
    sibling(pong, "Viewer", dir, sizeof dir);
    SDL_snprintf(obj_path, sizeof obj_path, "%s/assets/model.obj", dir);
    char *text = SDL_LoadFile(obj_path, NULL);
    ok = text && mesh_obj(text, &m, err, sizeof err);
    CHECK(ok && m.ni / 3 == 180 * 12 * 2, "the viewer's model: %d triangles", ok ? m.ni / 3 : 0);
    SDL_free(text);
    mesh_data_free(&m);

    // coins3d: compiled, played back from its replay (bit-exact), and the run's outcome: coins got, a life lost
    sibling(pong, "Coins3d", dir, sizeof dir);
    world *w = world_new();
    CHECK(world_load(w, dir, err, sizeof err), "loading %s: %s", dir, err);
    code *cc = code_new(w);
    for (int i = 0; i < code_count(cc); i++) CHECK(code_at(cc, i)->state == SYS_OK, "coins3d's %s compiles: %s", code_at(cc, i)->name, code_at(cc, i)->message);
    timeline *t = tl_new(w, cc);
    world_commit(w, "play");
    char checked[1100];
    if (find_test_file("coins3d.replay.json5", checked, sizeof checked)) {
        uint64_t want = 0, got = 0;
        CHECK(tl_replay(t, checked, &want, &got, err, sizeof err) && want == got, "%s: hash %016llx, expected %016llx", checked, (unsigned long long)got, (unsigned long long)want);
        node_h sn = world_at(w, "/data/state");
        const value *st = world_get_value(w, sn, world_kind(w, "state", false));
        const value *score = st ? value_get(st, "score") : NULL, *lives = st ? value_get(st, "lives") : NULL;
        CHECK(score && score->n >= 3, "coins got: %g", score ? score->n : -1);
        CHECK(lives && lives->n < 3, "a ball hit: %g lives left", lives ? lives->n : -1);
        int got_hidden = 0;               // got coins: hidden (drawn no more)
        kinds k = components_kinds(w);
        for (node_h c = world_first(w, world_at(w, "/objects/view/coins")); c.idx; c = world_next(w, c)) {
            const c_hidden *h = world_get(w, c, k.hidden);
            if (h && h->on) got_hidden++;
        }
        CHECK(score && got_hidden == (int)score->n, "%d coins hidden", got_hidden);
        // seeking back and forth: the same worlds
        int end = tl_now(t);
        uint64_t h_end = world_hash(w);
        tl_seek(t, end / 2);
        uint64_t h_mid = world_hash(w);
        tl_seek(t, 0);
        tl_seek(t, end);
        CHECK(world_hash(w) == h_end, "coins3d: seek to 0 and back to %d: the same world", end);
        tl_seek(t, end / 2);
        CHECK(world_hash(w) == h_mid, "coins3d: seek to %d: the same world", end / 2);
    } else tests_note("  (editor/tests/coins3d.replay.json5 not found: skipped)");
    tl_free(t); code_free(cc); world_free(w);
    // glTF (games/Viewer/assets: Replay's samples): every mesh where its node puts it, vertex colours, a picture
    {
        char vd[1024], f[1200], note[256];
        sibling(pong, "Viewer", vd, sizeof vd);
        mesh_data g;
        SDL_snprintf(f, sizeof f, "%s/assets/crate.glb", vd);
        bool ok = mesh_gltf(f, &g, err, sizeof err, note, sizeof note);
        CHECK(ok && g.ni == 12 * 3 && g.tex && g.tw > 0 && !*note, "crate.glb: %d triangles, its picture %dx%d (%s)", ok ? g.ni / 3 : 0, g.tw, g.th, ok ? note : err);
        if (ok) mesh_data_free(&g);
        SDL_snprintf(f, sizeof f, "%s/assets/ship.glb", vd);
        ok = mesh_gltf(f, &g, err, sizeof err, note, sizeof note);
        int coloured = 0;
        for (int i = 0; ok && i < g.nv; i++) coloured += g.v[i].rgba[0] != 255 || g.v[i].rgba[1] != 255 || g.v[i].rgba[2] != 255;
        CHECK(ok && g.ni == 8 * 3 && coloured > 0 && !g.tex, "ship.glb: %d triangles over its 2 meshes, %d vertices coloured", ok ? g.ni / 3 : 0, coloured);
        if (ok) mesh_data_free(&g);
        SDL_snprintf(f, sizeof f, "%s/assets/arm.glb", vd);
        ok = mesh_gltf(f, &g, err, sizeof err, note, sizeof note);
        CHECK(ok && g.ni == 36 * 3 && g.anim && g.anim->nclips == 1 && !*note, "arm.glb: its rest pose, its skin and clip (the suite \"anim\" poses it) %s", ok ? note : err);
        if (ok) mesh_data_free(&g);
        CHECK(!mesh_file("no such file.glb", &g, err, sizeof err, note, sizeof note), "no such glTF: false (%s)", err);
    }
    return SUITE_END();
}

world *tests_scene3d(void) {
    world *w = world_new();
    kinds k = components_kinds(w);
    node_h cam = world_child(w, world_root(w), "view", true);
    value v;
    char err[256];
    value_parse("{ w: 256, h: 256, fov: 50, eye: [3, 4, 6], at: [0, 0.3, 0], clear: [30, 34, 46], ambient: [70, 74, 86],"
                " sun: { dir: [-0.5, -1, -0.4], color: [255, 250, 240] }, shadows: { size: 512, area: 8 } }", &v, err, sizeof err);
    int kc = world_kind(w, "camera3d", true);
    world_add(w, cam, kc);                // (a value: there first, then set)
    world_set_value(w, cam, kc, &v);
    value_free(&v);
    k = components_kinds(w);
    struct { const char *name, *mesh, *tex; float x, y, z, ry, s; uint8_t c[4]; bool wire; } items[] = {
        { "floor", "plane", "/test.png", 0, 0, 0, 0, 6, { 200, 200, 200, 255 }, false },
        { "cube", "cube", "", -1, 0.5f, 0, 0.6f, 1, { 230, 90, 80, 255 }, false },
        { "ball", "sphere", "", 1.2f, 0.5f, -0.5f, 0, 1, { 240, 200, 70, 255 }, false },
        { "ring", "torus", "", 0.3f, 0.4f, 1.6f, 0.3f, 1, { 90, 160, 240, 255 }, true },
    };
    for (int i = 0; i < 4; i++) {
        node_h n = world_child(w, cam, items[i].name, true);
        c_transform3d *t = world_add(w, n, k.transform3d);
        t->x = items[i].x; t->y = items[i].y; t->z = items[i].z; t->ry = items[i].ry; t->s = items[i].s;
        c_mesh *m = world_add(w, n, k.mesh);
        m->value = world_intern(w, items[i].mesh);
        m->texture = world_intern(w, items[i].tex);
        memcpy(m->color, items[i].c, 4);
        m->wire = items[i].wire;
    }
    node_h cfg = world_child(w, world_root(w), "config", true);   // the game area: the picture's size
    value_parse("{ w: 256, h: 256 }", &v, err, sizeof err);
    int kw = world_kind(w, "window", true);
    world_add(w, cfg, kw);
    world_set_value(w, cfg, kw, &v);
    value_free(&v);
    world_commit(w, "scene");
    return w;
}

// ---- particles and plugins ------------------------------------------------------------------------------------

int tests_plugins(const char *pong) {
    tests_start("plugins");
    int passed = 0, failed = 0;
    char err[512], dir[1024];
    (void)pong;
    // the presets, and the defaults for what an effect leaves out
    int presets = 0;
    for (int i = 0; fx_preset_name(i); i++) {
        fx_def d;
        if (fx_preset(&d, fx_preset_name(i))) presets++;
    }
    CHECK(presets == 8, "8 presets: %d", presets);
    fx_def d, e;
    memset(&d, 0, sizeof d); memset(&e, 0, sizeof e);   // (memcmp below: their padding too)
    CHECK(fx_parse(&d, "{ rate: 12, color: [[1, 2, 3, 4]] }", err, sizeof err) && d.rate == 12 && d.max == 400 && d.color[0][2] == 3 && d.color[1][0] == 255,
          "an effect: its fields, the defaults for the rest");
    CHECK(fx_parse(&d, "{ max: 99999, life: [0, -1], size_var: 7, shape: 'blob' }", err, sizeof err) && d.max == 20000 && d.life[0] == 0.01f
          && d.life[1] == d.life[0] && d.size_var == 1 && d.shape == FX_POINT, "an effect's limits (Replay's check)");
    CHECK(!fx_parse(&d, "{ rate: ", err, sizeof err), "a broken .pfx: %s", err);
    // a file: saved, read back the same, saved again byte for byte the same
    char a[1100], b[1100];
    SDL_snprintf(a, sizeof a, "%stest_fx_a.pfx", SDL_GetBasePath() ? SDL_GetBasePath() : "");
    SDL_snprintf(b, sizeof b, "%stest_fx_b.pfx", SDL_GetBasePath() ? SDL_GetBasePath() : "");
    fx_preset(&d, "magic");
    bool ok = fx_save(&d, a) && fx_load(&e, a, err, sizeof err) && fx_save(&e, b);
    size_t na = 0, nb = 0;
    char *ta = ok ? SDL_LoadFile(a, &na) : NULL, *tb = ok ? SDL_LoadFile(b, &nb) : NULL;
    CHECK(ok && ta && tb && na == nb && !memcmp(ta, tb, na) && !memcmp(&d, &e, sizeof d), "a .pfx saved and read back: the same (%zu bytes)", na);
    SDL_free(ta); SDL_free(tb);
    // the simulation: the same seed, the same particles; a rate makes about that many a second
    fx x, y;
    fx_preset(&d, "fire");
    fx_init(&x, &d, 7); fx_init(&y, &d, 7);
    for (int i = 0; i < 120; i++) { fx_step(&x, 1 / 60.0f); fx_step(&y, 1 / 60.0f); }
    CHECK(x.n == y.n && x.n > 0 && !memcmp(x.ps, y.ps, sizeof *x.ps * x.n), "the same seed: the same %d particles", x.n);
    CHECK(x.spawned >= 178 && x.spawned <= 180, "rate 90 for 2 s: %d made", x.spawned);
    fx_look_t l;
    fx_look(&x, 0, &l);
    CHECK(l.size > 0 && l.rgba[3] <= 230, "a particle's look");
    fx_free(&x); fx_free(&y);
    fx_preset(&d, "explosion");
    fx_init(&x, &d, 1);
    fx_step(&x, 0.01f);
    CHECK(x.n == 140, "a burst: %d at once", x.n);
    fx_free(&x);

    // the plugins: every one compiles; particles opens, saves and closes a .pfx through the host
    plugins *ps = plugins_new();
    SDL_snprintf(dir, sizeof dir, "%s", plugins_dir(ps));
    CHECK(dir[0], "plugins/ found");
    int found = 0;
    for (int i = 0; i < plugins_count(ps); i++) {
        const plugin_info *pi = plugins_at(ps, i);
        CHECK(pi->state == PLUG_OK, "plugin %s compiles: %s", pi->name, pi->message);
        if (!strcmp(pi->name, "particles")) { found++; CHECK(!strcmp(pi->files, "pfx"), "particles opens .pfx: \"%s\"", pi->files); }
    }
    CHECK(found == 1, "the particles plugin");
    fx_preset(&d, "rain");
    fx_save(&d, a);
    {
        int pf = plugins_claim(ps, a), pn = plugins_claim(ps, "x.png"), pa = plugins_claim(ps, "x.atlas");
        CHECK(pf >= 0 && !strcmp(plugins_at(ps, pf)->name, "particles"), "a .pfx is the particles plugin's");
        CHECK(pn >= 0 && !strcmp(plugins_at(ps, pn)->name, "pictures") && pa >= 0 && !strcmp(plugins_at(ps, pa)->name, "atlas"), "a .png the pictures', an .atlas the atlas'");
        CHECK(plugins_claim(ps, "x.unknown") < 0, "a .unknown nobody's");
        CHECK(plugins_has_menu(ps, pa) && !plugins_has_menu(ps, pf), "the atlas plugin has menu items, particles none");
    }
    plugin_doc *doc = plugins_open(ps, a);
    CHECK(doc && !plugins_doc_dirty(doc), "particles opened %s", a);
    remove(a);
    CHECK(doc && plugins_save(doc) && fx_load(&e, a, err, sizeof err) && !memcmp(&d, &e, sizeof d), "particles saved it (the same effect)");
    plugins_close(doc);
    char sfx[1100];                       // sfxr: a .sfx opened, saved (the same sound)
    SDL_snprintf(sfx, sizeof sfx, "%stest_plug.sfx", SDL_GetBasePath() ? SDL_GetBasePath() : "");
    sfxr_params s0, s1;
    sfxr_preset(&s0, "coin", 1);
    sfxr_save(&s0, sfx);
    plugin_doc *sd = plugins_open(ps, sfx);
    remove(sfx);
    CHECK(sd && plugins_save(sd) && sfxr_load(&s1, sfx, err, sizeof err) && fabs(s1.base_freq - s0.base_freq) < 1e-4, "sfxr opened and saved a .sfx");
    plugins_close(sd);
    remove(sfx);
    bool had_tiles_global;
    {
        char tl[1100];
        SDL_PathInfo hi;
        SDL_snprintf(tl, sizeof tl, "%stiles.png", SDL_GetBasePath() ? SDL_GetBasePath() : "");
        had_tiles_global = SDL_GetPathInfo(tl, &hi);
    }
    {   // the level generators: Replay's maps, cell for cell (hashes of the rows plugins/dungeon and plugins/terrain's
        // gen.lua make for these settings: ground's rows, then decor's, "%02x" a cell, ".." none)
        struct { const char *file, *json; unsigned long long hash; } lv[] = {
            { "t_dungeon.dungeon", "{}", 0x5da3e99c3bdd451full },
            { "t_crypt.dungeon", "{ clutter: 0.04, doors: true, h: 40, loops: 0.4, room_max: 8, room_min: 3, rooms: 14, seed: 2026, theme: 'crypt', torches: 0.25, w: 64 }", 0x48e460def90de126ull },
            { "t_cave.dungeon", "{ theme: 'cave', seed: 99, w: 70, h: 50, rooms: 20 }", 0xf674a8b26035239eull },
            { "t_terrain.terrain", "{}", 0xc317408d1e54f62aull },
            { "t_islands.terrain", "{ beach: 0.04, dry: 0.2, flowers: 0.05, h: 64, hills: 0.72, island: true, octaves: 5, scale: 20, seed: 7, shores: true, snow: 0.86, trees: 0.35, w: 96, water: 0.38 }", 0x5b8835dd015dac3ull },
        };
        const char *base = SDL_GetBasePath() ? SDL_GetBasePath() : "";
        char tiles[1100];
        SDL_snprintf(tiles, sizeof tiles, "%stiles.png", base);
        SDL_PathInfo had;
        bool had_tiles = SDL_GetPathInfo(tiles, &had);
        for (int i = 0; i < 5; i++) {
            char f[1100], mapf[1100];
            SDL_snprintf(f, sizeof f, "%s%s", base, lv[i].file);
            SDL_snprintf(mapf, sizeof mapf, "%s%.*s.tmap", base, (int)(strrchr(lv[i].file, '.') - lv[i].file), lv[i].file);
            SDL_SaveFile(f, lv[i].json, strlen(lv[i].json));
            plugin_doc *ld = plugins_open(ps, f);
            tmap m = { 0 };
            bool ok = ld && plugins_save(ld) && tmap_load(&m, mapf, err, sizeof err) && m.nlayers >= 2;
            unsigned long long h = 0xcbf29ce484222325ull;
            for (int L = 0; ok && L < 2; L++)
                for (int y = 0; y < m.h; y++) {
                    for (int x = 0; x < m.w; x++) {
                        char c[3];
                        int t = tmap_get(&m, L, x, y);
                        if (t < 0) SDL_strlcpy(c, "..", sizeof c); else SDL_snprintf(c, sizeof c, "%02x", t);
                        for (int k = 0; k < 2; k++) h = (h ^ (unsigned char)c[k]) * 0x100000001b3ull;
                    }
                    h = (h ^ '\n') * 0x100000001b3ull;
                }
            CHECK(ok && h == lv[i].hash, "levels: %s makes Replay's map (%016llx, %dx%d)", lv[i].file, h, m.w, m.h);
            tmap_free(&m);
            if (ld) plugins_close(ld);
            remove(f); remove(mapf);
        }
        if (!had_tiles) remove(tiles);    // (Write map copied the tileset beside them)
    }
    // Replay's Lua run with the engine's math under it (editor/engine/rmath.c: fdlibm, preloaded under Lua in place of
    // the C library's sin, exp, pow...), so these hold on every OS: the C libraries differ in last bits, and the bits
    // grow over the steps. (sheep: no sin or cos in its path: the same with either.)
    {   // flocks: Replay's boids, to the bit (hashes of runtime/flock.lua's x, y, vx, vy, shade after these steps)
        struct { const char *name; int steps; bool goal; double gx, gy; int np; unsigned long long hash; } fl[] = {
            { "birds", 200, true, 50, 30, 1, 0x5e8eacfb22acfa1eull }, { "sheep", 150, false, 0, 0, 1, 0xb96e59eaab4635f0ull },
            { "bees", 100, true, -60, 40, 0, 0xde669eb12a1b0099ull },
        };
        double pred[2][2] = { { -100, 0 }, { 0, 0 } }, rocks[9] = { -120, -40, 30, 90, 60, 40, 30, -110, 22 };
        for (int i = 0; i < 3; i++) {
            flock_def fd;
            flock_preset(&fd, fl[i].name);
            flock_check(&fd);
            flock f;
            flock_init(&f, &fd, 1, -1);
            flock_opts o = { .goal = fl[i].goal, .gx = fl[i].gx, .gy = fl[i].gy, .predators = pred[i == 0 ? 0 : 1], .np = fl[i].np,
                             .obstacles = i == 0 ? rocks : NULL, .no = i == 0 ? 3 : 0 };
            for (int k = 0; k < fl[i].steps; k++) flock_step(&f, &fd, 1.0 / 60, &o);
            unsigned long long h = 0xcbf29ce484222325ull;
            for (int k = 0; k < f.n * 5; k++) {
                char t[40];
                int n = SDL_snprintf(t, sizeof t, k ? ",%.17g" : "%.17g", f.b[k]);
                for (int c = 0; c < n; c++) h = (h ^ (unsigned char)t[c]) * 0x100000001b3ull;
            }
            CHECK(h == fl[i].hash, "flock: %s flies as Replay's (%016llx, %d boids)", fl[i].name, h, f.n);
            flock_free(&f);
        }
        {   // sound graphs: Replay's samples (hashes of runtime/soundgraph.lua's, its Lua: every sample, %.17g); pad is
            // bell.soundgraph (beside it) through Paulstretch, a chorus and a reverb
            struct { const char *name; int n; unsigned long long hash; } sgs[] = {
                { "bell", 70560, 0xd28d335e2e1beea4ull }, { "explosion", 57330, 0x088d8e26975237a9ull }, { "laser", 15434, 0x82ab471953f2311aull },
                { "robot", 52920, 0x975261600e99bbe3ull }, { "pad", 176400, 0x4918d91f213f4cb6ull },
            };
            char sgdir[1200];
            SDL_snprintf(sgdir, sizeof sgdir, "%s/soundgraph/templates/", plugins_dir(ps));
            sg_graph *g = malloc(sizeof *g);
            for (int i = 0; i < 5; i++) {
                char f[1400];
                SDL_snprintf(f, sizeof f, "%s%s.soundgraph", sgdir, sgs[i].name);
                double *smp = NULL;
                sg_info info;
                int n = sg_load(g, f, err, sizeof err) ? sg_render_d(g, sgdir, &smp, &info) : 0;
                unsigned long long h = 0xcbf29ce484222325ull;
                for (int k = 0; k < n; k++) {
                    char t[40];
                    int m = SDL_snprintf(t, sizeof t, k ? ",%.17g" : "%.17g", smp[k]);
                    for (int c = 0; c < m; c++) h = (h ^ (unsigned char)t[c]) * 0x100000001b3ull;
                }
                CHECK(n == sgs[i].n && h == sgs[i].hash, "soundgraph: %s sounds as Replay's (%d samples, %016llx)", sgs[i].name, n, h);
                free(smp);
            }
            free(g);
        }
        {   // bullet stages: Replay's (a hash of runtime/bullets.lua's bullets every second for 30 s, the boss weakening by itself)
            struct { const char *name; unsigned long long hash; int nb; } bs[] = { { "stage", 0xb1c351a8b34169c5ull, 59 }, { "starfall", 0x88f82b0489753abdull, 47 } };
            bul_def *bd = malloc(sizeof *bd);
            for (int i = 0; i < 2; i++) {
                char f[1400];
                SDL_snprintf(f, sizeof f, "%s/bullets/templates/%s.bullets", plugins_dir(ps), bs[i].name);
                bul_stage sgs;
                bool ok = bul_load(bd, f, err, sizeof err);
                bul_stage_new(bd, &sgs, 1);
                unsigned long long h = 0xcbf29ce484222325ull;
                for (int k = 1; ok && k <= 1800; k++) {
                    bul_stage_step(bd, &sgs, 1.0 / 60, 0, 250);
                    if (sgs.has_boss) sgs.bhp -= 12.0 / 60;
                    if (k % 60) continue;
                    char t[100];
                    int m = SDL_snprintf(t, sizeof t, "%d %d %d;", k, sgs.bul.nb, sgs.nships);
                    for (int c = 0; c < m; c++) h = (h ^ (unsigned char)t[c]) * 0x100000001b3ull;
                    for (int q = 0; q < sgs.bul.nb; q++) {
                        m = SDL_snprintf(t, sizeof t, "%.17g,%.17g;", sgs.bul.b[q].x, sgs.bul.b[q].y);
                        for (int c = 0; c < m; c++) h = (h ^ (unsigned char)t[c]) * 0x100000001b3ull;
                    }
                }
                CHECK(ok && h == bs[i].hash && sgs.bul.nb == bs[i].nb, "bullets: %s plays as Replay's (%016llx, %d bullets)", bs[i].name, h, sgs.bul.nb);
                bul_stage_free(&sgs);
            }
            free(bd);
        }
        char ff[1100];                    // a .flock: saved, read back the same
        SDL_snprintf(ff, sizeof ff, "%stest.flock", SDL_GetBasePath() ? SDL_GetBasePath() : "");
        flock_def f0, f1;
        flock_preset(&f0, "bats");
        f0.edges = FLOCK_WRAP;
        CHECK(flock_save(&f0, ff) && flock_load(&f1, ff, err, sizeof err) && f1.count == 40 && f1.edges == FLOCK_WRAP && f1.max_force == 420
              && f1.color[0] == 70, "a .flock saved and read back");
        {   // the options menu (engine/options.c, Replay's runtime/options.lua plus pages): its template read, keys, a page
            char f[1400];
            SDL_snprintf(f, sizeof f, "%s/options/templates/options.options", plugins_dir(ps));
            opt_def *d = malloc(sizeof *d);
            opt_state *st = malloc(sizeof *st);
            bool ok = opt_load(d, f, err, sizeof err);
            CHECK(ok && !d->errors[0] && d->ntabs == 4 && d->npages == 1 && !d->flat, "options: the template read (%d tabs, %d pages) %s %s", d->ntabs, d->npages, err, d->errors);
            opt_init(d, st);
            opt_open(d, st);
            int q = opt_find(d, "quality"), bloom = opt_find(d, "bloom"), shake = opt_find(d, "shake"), sfx = opt_find(d, "sfx");
            CHECK(q >= 0 && bloom >= 0 && shake >= 0 && sfx >= 0 && d->items[opt_find(d, "advanced")].type == OPT_PAGE, "options: its items found");
            // keys: e (the next tab: Video), down (Quality), right (High -> wraps? no: the last stays), left (Medium)
            #define K(k) (opt_key(d, st, k, true), opt_key(d, st, k, false))
            K("e"); K("down"); K("left");
            CHECK(st->tab == 1 && !strcmp(st->edit[q].s, "Medium") && !strcmp(opt_value(d, st, "quality")->s, "High") && opt_dirty(d, st),
                  "options: e, down, left: Quality Medium, not applied yet (tab %d, %s)", st->tab, st->edit[q].s);
            K("down"); K("return");   // Advanced: its page
            CHECK(st->npage == 1 && st->focus == 0, "options: Enter on a page goes into it (%d deep)", st->npage);
            K("down"); K("left"); K("left");   // Screen shake: 1 - 0.1 - 0.1
            CHECK(fabs(st->edit[shake].n - 0.8) < 1e-9, "options: a slider steps (%.17g)", st->edit[shake].n);
            K("escape");   // out of the page (the changes kept, not applied)
            CHECK(st->npage == 0 && st->open && !st->confirm, "options: Escape leaves the page first");
            K("escape");   // back, changes not applied: Apply / Discard / Cancel
            CHECK(st->confirm && st->open, "options: Back with changes asks");
            K("return");   // (Apply)
            CHECK(!st->open && opt_value(d, st, "quality") && !strcmp(opt_value(d, st, "quality")->s, "Medium") && fabs(opt_value(d, st, "shake")->n - 0.8) < 1e-9,
                  "options: Apply: the values are the menu's, closed");
            opt_event ev[32];
            int nev = opt_events(st, ev, 32), changes = 0, applied = 0;
            for (int i = 0; i < nev; i++) changes += ev[i].kind == OPT_EV_CHANGE, applied += ev[i].kind == OPT_EV_APPLY;
            CHECK(applied == 1 && changes == 0, "options: events: applied once, no changes (none live; %d applied, %d changes)", applied, changes);
            // a slider's snapping: the dead zone near its ends; the step
            CHECK(opt_snap(&d->items[sfx], 0.015) == 0 && opt_snap(&d->items[sfx], 0.99) == 1 && fabs(opt_snap(&d->items[sfx], 0.52) - 0.5) < 1e-9,
                  "options: snapping (%g %g %g)", opt_snap(&d->items[sfx], 0.015), opt_snap(&d->items[sfx], 0.99), opt_snap(&d->items[sfx], 0.52));
            // values saved and read back into a fresh state
            char *vals = opt_values_write(d, st);
            opt_state *st2 = malloc(sizeof *st2);
            opt_init(d, st2);
            opt_values_read(d, st2, vals);
            CHECK(vals && opt_value(d, st2, "quality") && !strcmp(opt_value(d, st2, "quality")->s, "Medium") && fabs(opt_value(d, st2, "shake")->n - 0.8) < 1e-9 &&
                  opt_value(d, st2, "hints")->n == 1, "options: values saved and read back");
            free(vals);
            // the mouse: the Audio tab clicked (its hit from the last drawing), then Reset to the defaults
            opt_open(d, st);
            ui2d_ctx *u = ui2d_new();
            ui2d_input in = { 0 };
            ui2d_begin(u, 640, 480, &in);
            opt_draw(d, st, u, NULL, 320, 240, 1);
            ui2d_end(u);
            int clicked = 0;
            for (int k = 0; k < st->nhits; k++)
                if (st->hits[k].tab == 2) {
                    opt_mouse(d, st, st->hits[k].x + 2, st->hits[k].y + 2, true, 0);
                    opt_mouse(d, st, st->hits[k].x + 2, st->hits[k].y + 2, false, 0);
                    clicked = 1;
                }
            CHECK(clicked && st->tab == 2, "options: a tab clicked (%d)", st->tab);
            opt_reset(d, st);
            CHECK(!strcmp(st->edit[q].s, "High") && st->edit[shake].n == 1, "options: Reset: the defaults");
            ui2d_free(u);
            // its text written canonically: read again, the same
            char *t1 = opt_write(d);
            opt_def *d2 = malloc(sizeof *d2);
            bool ok2 = t1 && opt_parse(d2, t1, err, sizeof err);
            char *t2 = ok2 ? opt_write(d2) : NULL;
            CHECK(t2 && !strcmp(t1, t2) && d2->npages == 1, "options: written, read, written: the same");
            free(t1); free(t2); free(d2); free(st2); free(st); free(d);
            #undef K
        }
        {   // every new plugin's templates: open, save; then again: the same bytes (their formats written canonically)
            static const char *tpl[] = { "localization/templates/strings.loc", "dialog/templates/dialog.dialog", "spriteanim/templates/slime.anim",
                                         "spriteanim/templates/sprite.anim", "levels/templates/crypt.dungeon", "levels/templates/islands.terrain",
                                         "flock/templates/fish.flock", "soundgraph/templates/laser.soundgraph", "bullets/templates/stage.bullets",
                                         "bullets/templates/starfall.bullets", "options/templates/options.options" };
            for (int i = 0; i < (int)SDL_arraysize(tpl); i++) {
                char src[1400], dst[1400], mapf[1400];
                SDL_snprintf(src, sizeof src, "%s/%s", plugins_dir(ps), tpl[i]);
                const char *ext = strrchr(tpl[i], '.');
                SDL_snprintf(dst, sizeof dst, "%stest_tpl%s", SDL_GetBasePath() ? SDL_GetBasePath() : "", ext);
                bool ok = SDL_CopyFile(src, dst);
                size_t n1 = 0, n2 = 0;
                char *t1 = NULL, *t2 = NULL;
                for (int k = 0; ok && k < 2; k++) {
                    plugin_doc *td = plugins_open(ps, dst);
                    ok = td && plugins_save(td);
                    if (td) plugins_close(td);
                    if (k == 0) t1 = SDL_LoadFile(dst, &n1); else t2 = SDL_LoadFile(dst, &n2);
                }
                CHECK(ok && t1 && t2 && n1 == n2 && !memcmp(t1, t2, n1), "%s: opened and saved, the same again (%zu bytes)", tpl[i], n2);
                SDL_free(t1); SDL_free(t2);
                remove(dst);
                SDL_snprintf(mapf, sizeof mapf, "%scrypt.tmap", SDL_GetBasePath() ? SDL_GetBasePath() : "");   // (the levels' maps)
                remove(mapf);
                SDL_snprintf(mapf, sizeof mapf, "%sislands.tmap", SDL_GetBasePath() ? SDL_GetBasePath() : "");
                remove(mapf);
            }
            char tiles[1400];
            SDL_snprintf(tiles, sizeof tiles, "%stiles.png", SDL_GetBasePath() ? SDL_GetBasePath() : "");
            if (!had_tiles_global) remove(tiles);
        }
        plugin_doc *fdoc = plugins_open(ps, ff);
        CHECK(fdoc && plugins_save(fdoc), "the flock plugin opens and saves it");
        if (fdoc) plugins_close(fdoc);
        remove(ff);
    }
    {   // sound files: each kind decoded (editor/tests/sounds.h: a 440 Hz beep, 0.25 s at 11025 Hz, 1/16 loud: rms 0.044)
        char sp[1100], ogg[1100] = "";
        const char *pref = SDL_GetPrefPath("replay2", "tests");
        for (int i = 0; i < (int)SDL_arraysize(test_sounds); i++) {
            SDL_snprintf(sp, sizeof sp, "%s%s", pref ? pref : "./", test_sounds[i].name);
            SDL_SaveFile(sp, test_sounds[i].data, test_sounds[i].size);
            int n = 0, rate = 0;
            float *m = snd_load_mono(sp, &n, &rate);
            double e2 = 0;
            for (int k = 0; k < n; k++) e2 += (double)m[k] * m[k];
            double rms = n ? sqrt(e2 / n) : 0;
            CHECK(m && rate == 11025 && n > 2600 && n < 4200 && rms > 0.035 && rms < 0.055, "%s: %d samples at %d Hz, rms %.3f", test_sounds[i].name, n, rate, rms);
            free(m);
            if (strstr(sp, ".ogg")) SDL_strlcpy(ogg, sp, sizeof ogg); else remove(sp);
        }
        snd_file *f = snd_open(ogg);
        float buf[8192];
        int a1 = f ? snd_read(f, buf, 8192) : 0, a2 = f && snd_rewind(f) ? snd_read(f, buf, 8192) : -1;
        CHECK(f && a1 > 0 && a1 == a2, "streamed: read, rewound, the same again (%d, %d frames)", a1, a2);
        snd_close(f);
        remove(ogg);
        SDL_free((void *)pref);
    }
    plugins_free(ps);
    {   // the editor's: what they open read from their text; compiled when a file of theirs opens
        plugins *lz = plugins_new_lazy();
        int n = plugins_count(lz), waiting = plugins_pending(lz);
        CHECK(n > 0 && waiting == n, "lazy: %d plugins found, none compiled (%d wait)", n, waiting);
        int pc = plugins_claim(lz, "x.png"), pa = plugins_claim(lz, "x.atlas");
        CHECK(pc >= 0 && !strcmp(plugins_at(lz, pc)->name, "pictures") && pa >= 0 && plugins_at(lz, pc)->state == PLUG_WAITING, "what they open known without compiling");
        char png[1100];
        SDL_snprintf(png, sizeof png, "%stest_lazy.png", SDL_GetBasePath() ? SDL_GetBasePath() : "");
        unsigned char px[16] = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255 };
        atlas_write_png(px, 2, 2, png);
        plugin_doc *pd = plugins_open(lz, png);
        CHECK(pd && plugins_at(lz, pc)->state == PLUG_OK && plugins_pending(lz) == n - 1, "a picture opened: pictures compiled, only it");
        plugins_close(pd);
        remove(png);
        CHECK(plugins_compile(lz, -1) == n - 1 && !plugins_pending(lz), "then the rest");
        plugins_free(lz);
    }
    remove(a); remove(b);
    // sfxr: the same sounds as Replay's (runtime/sfxr.lua: these lengths, samples and parameters)
    struct { const char *kind; unsigned seed; int n; double s1000, base; } ref[] = {
        { "coin", 1, 22647, -0.198771, 0.866619 }, { "laser", 2, 3001, -0.168117, 0.829168 },
        { "explosion", 3, 8450, 0.482530, 0.166957 }, { "jump", 1, 19159, 0.211404, 0.577151 },
    };
    for (int i = 0; i < 4; i++) {
        sfxr_params sp;
        float *smp = NULL;
        bool okp = sfxr_preset(&sp, ref[i].kind, ref[i].seed);
        int n = okp ? sfxr_render(&sp, 1, 4, &smp) : 0;
        CHECK(n == ref[i].n && fabs(smp[999] - ref[i].s1000) < 1e-5 && fabs(sp.base_freq - ref[i].base) < 1e-5,
              "sfxr %s %u: %d samples, as Replay's (%d)", ref[i].kind, ref[i].seed, n, ref[i].n);
        free(smp);
    }
    sfxr_params sp, sq2;
    sfxr_preset(&sp, "powerup", 3);
    sfxr_mutate(&sp, 4);
    SDL_snprintf(a, sizeof a, "%stest_sfx_a.sfx", SDL_GetBasePath() ? SDL_GetBasePath() : "");
    CHECK(sfxr_save(&sp, a) && sfxr_load(&sq2, a, err, sizeof err) && fabs(sq2.base_freq - sp.base_freq) < 1e-4 && sq2.wave == sp.wave,
          "a .sfx saved and read back (to 4 places)");
    CHECK(sfxr_parse(&sq2, "{ wave: 'noise', base_freq: 7, volume: -1 }", err, sizeof err) && sq2.wave == 3 && sq2.base_freq == 1 && sq2.volume == 0,
          "a .sfx's wave by name, its limits");
    float *smp = NULL;
    int n = sfxr_render(&sp, 1, 4, &smp);
    SDL_snprintf(b, sizeof b, "%stest_sfx_b.wav", SDL_GetBasePath() ? SDL_GetBasePath() : "");
    size_t nw = 0;
    char *wav = sfxr_save_wav(smp, n, b) ? SDL_LoadFile(b, &nw) : NULL;
    CHECK(wav && nw == 44 + (size_t)n * 2 && !memcmp(wav, "RIFF", 4) && !memcmp(wav + 8, "WAVE", 4), "a .wav of it: %zu bytes", nw);
    SDL_free(wav);
    // sounds through a device (SDL's dummy one: no sound card needed): an .sfx and a .wav of a world's assets/
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    char wdir[1100];
    SDL_snprintf(wdir, sizeof wdir, "%stest_sfx_world", SDL_GetBasePath() ? SDL_GetBasePath() : "");
    char adir[1200], f1[1300], f2[1300];
    SDL_snprintf(adir, sizeof adir, "%s/assets", wdir);
    SDL_CreateDirectory(adir);
    SDL_snprintf(f1, sizeof f1, "%s/zap.sfx", adir);
    SDL_snprintf(f2, sizeof f2, "%s/zap2.wav", adir);
    sfxr_save(&sp, f1);
    sfxr_save_wav(smp, n, f2);
    free(smp);
    if (audio_init()) {
        int h1 = audio_sound(wdir, "zap", 1, 0, 1), h2 = audio_sound(wdir, "zap2.wav", 0.5f, -1, 1.5f), h3 = audio_sound(wdir, "nothing", 1, 0, 1);
        CHECK(h1 > 0 && h2 > 0 && h3 == 0 && audio_playing(h1), "sounds played: zap (.sfx), zap2.wav; none for a missing one");
        int many = 0;
        for (int i = 0; i < 20; i++) if (audio_sound(wdir, "zap", 1, 0, 1)) many++;
        CHECK(many == 20 && !audio_playing(h1), "20 more: each plays, the oldest stop (16 at once)");
        audio_stop(0);
        CHECK(!audio_playing(h2), "all stopped");
        // a system's: rp_sound plays, but not while the timeline is quiet (a seek)
        world *ww = world_new();
        CHECK(world_load(ww, wdir, err, sizeof err), "a world of just assets/: %s", err);
        code *cw = code_new(ww);
        char got1[64] = "", got2[64] = "";
        code_quiet(cw, true);
        code_eval(cw, "rp_sound(w, \"zap\", 1)", world_root(ww), got1, sizeof got1);
        code_quiet(cw, false);
        code_eval(cw, "rp_sound(w, \"zap\", 1)", world_root(ww), got2, sizeof got2);
        CHECK(!strcmp(got1, "0") && atoi(got2) > 0, "rp_sound: silent while quiet (%s), plays after (%s)", got1, got2);
        code_free(cw); world_free(ww);
        audio_stop(0);
        audio_quit();
    } else tests_note("  (no audio driver here, not even SDL's dummy one: sounds not tested)");
    remove(f1); remove(f2); SDL_RemovePath(adir); SDL_RemovePath(wdir);
    remove(a); remove(b);
    return SUITE_END();
}

// ---- the asset browser ---------------------------------------------------------------------------------------------

int tests_browser(void) {
    tests_start("browser");
    int passed = 0, failed = 0;
    // searching: a part of the name, any case; with * or ?, the whole of it
    CHECK(browser_match("", "ship.png"), "nothing: all");
    CHECK(browser_match("SHI", "ship.png") && browser_match("png", "ship.png") && !browser_match("rock", "ship.png"), "a part, any case");
    CHECK(browser_match("*.png", "ship.png") && !browser_match("*.png", "ship.png.bak") && browser_match("*.PNG", "a.png"), "*.png");
    CHECK(browser_match("ship?.png", "ship2.png") && !browser_match("ship?.png", "ship.png"), "?: one character");
    CHECK(browser_match("*o*k*", "rocks") && browser_match("**", "x") && !browser_match("a*b", "ab c"), "several *");
    // a drop on the 2D game: its point in game units (the area's centre: 0, 0; the target scaled to fit)
    world *w = tests_scene();
    float x = 1, y = 1;
    draw2d_to_world(w, NULL, 256, 256, 128, 128, &x, &y);
    CHECK(fabsf(x) < 1e-4f && fabsf(y) < 1e-4f, "centre: %g, %g", x, y);
    float x1, y1, x2, y2;
    draw2d_to_world(w, NULL, 256, 256, 256, 0, &x1, &y1);
    draw2d_to_world(w, NULL, 512, 512, 512, 0, &x2, &y2);   // (twice the target: the same game point)
    CHECK(x1 > 0 && y1 < 0 && fabsf(x2 - x1) < 1e-3f && fabsf(y2 - y1) < 1e-3f, "the corner, 1x and 2x: %g, %g and %g, %g", x1, y1, x2, y2);
    world_free(w);
    // a drop on a 3D view: where the ray through the point meets the ground
    world *w3 = tests_scene3d();
    float at[3] = { 0 };
    node_h cam = draw2d_ground(w3, NULL, 256, 256, 128, 128, at);
    // the centre's ray: eye (3, 4, 6) through at (0, 0.3, 0), on to y = 0
    float t = 4 / 3.7f;
    CHECK(cam.idx != 0, "a 3D view under the centre");
    CHECK(fabsf(at[1]) < 1e-3f && fabsf(at[0] - (3 - 3 * t)) < 0.02f && fabsf(at[2] - (6 - 6 * t)) < 0.02f, "the ground under the centre: %g %g %g", at[0], at[1], at[2]);
    node_h none = draw2d_ground(w3, NULL, 256, 256, -50, -50, at);   // (outside the view)
    CHECK(!none.idx, "outside: no 3D view");
    world_free(w3);
    return SUITE_END();
}

// ---- atlases --------------------------------------------------------------------------------------------------

static void solid_png(const char *path, int w, int h, unsigned char r, unsigned char g, unsigned char b) {
    unsigned char *px = malloc((size_t)w * h * 4);
    for (int i = 0; i < w * h; i++) { px[i * 4] = r; px[i * 4 + 1] = g; px[i * 4 + 2] = b; px[i * 4 + 3] = 255; }
    atlas_write_png(px, w, h, path);
    free(px);
}

int tests_atlas(void) {
    tests_start("atlas");
    int passed = 0, failed = 0;
    char dir[1024], f[1200], atl[1200], err[256];
    const char *pref = SDL_GetPrefPath("replay2", "tests");
    SDL_snprintf(dir, sizeof dir, "%satlasworld", pref ? pref : "./");
    rmtree(dir);
    SDL_snprintf(f, sizeof f, "%s/assets/parts", dir);
    SDL_CreateDirectory(f);
    static const struct { const char *name; int w, h; } pics[] = {
        { "a.png", 40, 30 }, { "b.png", 10, 50 }, { "c.png", 64, 64 }, { "d.png", 8, 8 }, { "parts/e.png", 20, 20 }, { "parts/f.png", 33, 17 }, { "skip.png", 5, 5 } };
    for (int i = 0; i < 7; i++) {
        SDL_snprintf(f, sizeof f, "%s/assets/%s", dir, pics[i].name);
        solid_png(f, pics[i].w, pics[i].h, (unsigned char)(30 * i + 20), (unsigned char)(200 - 20 * i), 99);
    }
    SDL_snprintf(atl, sizeof atl, "%s/assets/sheet.atlas", dir);
    FILE *fp = fopen(atl, "wb");
    if (fp) { fputs("// a test atlas\n{ sources: [\"*.png\", \"parts\"], exclude: [\"skip.png\"] }\n", fp); fclose(fp); }
    atlas_def d;
    atlas_defaults(&d);
    CHECK(atlas_load(&d, atl, err, sizeof err) && d.nsources == 2 && d.nexclude == 1 && !atlas_is_cut(&d), "loading: %s", err);
    unsigned char *px = NULL;
    int n = atlas_pack(&d, atl, &px, err, sizeof err);
    CHECK(n == 6 && d.nframes == 6, "6 packed (skip.png left out): %d (%s)", n, err);
    CHECK(d.w == 128 && d.h == 128, "a power-of-two sheet, as small as fits: %d x %d", d.w, d.h);
    CHECK(!strcmp(d.image, "/assets/sheet.atlas.png"), "the sheet: %s", d.image);
    bool inside = true, apart = true, pixels = true, named = true;
    for (int i = 0; i < d.nframes; i++) {
        atlas_frame *a = &d.frames[i];
        inside &= a->x >= 0 && a->y >= 0 && a->x + a->w <= d.w && a->y + a->h <= d.h;
        for (int j = 0; j < i; j++) {     // (padding 2 between: none closer)
            atlas_frame *b = &d.frames[j];
            apart &= a->x + a->w + 2 <= b->x || b->x + b->w + 2 <= a->x || a->y + a->h + 2 <= b->y || b->y + b->h + 2 <= a->y;
        }
        int k = -1;
        for (int p = 0; p < 7; p++) { char nm[64]; SDL_strlcpy(nm, pics[p].name, sizeof nm); *strrchr(nm, '.') = 0; if (!strcmp(nm, a->name)) k = p; }
        named &= k >= 0 && pics[k].w == a->w && pics[k].h == a->h;
        if (k >= 0 && px) {               // its corners: its colour
            const unsigned char *c = px + ((size_t)(a->y + a->h - 1) * d.w + a->x + a->w - 1) * 4;
            pixels &= c[0] == (unsigned char)(30 * k + 20) && c[1] == (unsigned char)(200 - 20 * k) && c[3] == 255;
        }
    }
    CHECK(inside && apart, "frames inside the sheet, 2 px apart");
    CHECK(named, "frames named by path, without the extension (\"parts/e\"), at their pictures' sizes");
    CHECK(pixels, "the pictures copied where their frames are");
    SDL_snprintf(f, sizeof f, "%s/assets/sheet.atlas.png", dir);
    CHECK(px && atlas_write_png(px, d.w, d.h, f) && atlas_save(&d, atl), "writing the sheet and the atlas");
    free(px);
    atlas_def e;
    atlas_defaults(&e);
    CHECK(atlas_load(&e, atl, err, sizeof err) && e.nframes == 6 && e.w == 128 && !strcmp(e.frames[0].name, d.frames[0].name) && !strncmp(e.comment, "// a test atlas", 15),
          "read back the same (its comment kept): %s", err);
    atlas_free(&e);
    d.power_of_two = false;
    n = atlas_pack(&d, atl, &px, err, sizeof err);
    CHECK(n == 6 && d.w < 128 && d.h <= 128, "not a power of two: cut to what's used (%d x %d)", d.w, d.h);
    free(px);
    d.max_size = 32;
    n = atlas_pack(&d, atl, &px, err, sizeof err);
    CHECK(n < 6 && err[0], "too small a max_size: what fits, and says so (%d: %s)", n, err);
    free(px);
    atlas_free(&d);
    // cut: segments of a picture
    unsigned char *pic = calloc(60 * 40 * 4, 1);
    for (int y = 0; y < 40; y++)
        for (int x = 0; x < 60; x++)
            if ((x >= 2 && x < 10 && y >= 3 && y < 9) || (x >= 20 && x < 30 && y >= 20 && y < 35) || (x == 50 && y >= 5 && y < 30) || (x == 51 && y == 30)) pic[(y * 60 + x) * 4 + 3] = 255;
    SDL_snprintf(f, sizeof f, "%s/assets/lcd.png", dir);
    atlas_write_png(pic, 60, 40, f);
    free(pic);
    SDL_snprintf(atl, sizeof atl, "%s/assets/lcd.atlas", dir);
    fp = fopen(atl, "wb");
    if (fp) { fputs("{ cut: \"lcd.png\" }", fp); fclose(fp); }
    atlas_defaults(&d);
    CHECK(atlas_load(&d, atl, err, sizeof err) && atlas_is_cut(&d), "a cut atlas: %s", err);
    n = atlas_segments(&d, atl, err, sizeof err);
    bool rects = n == 3 && d.frames[0].x == 2 && d.frames[0].w == 8 && d.frames[0].h == 6 && d.frames[1].h == 26 && d.frames[1].w == 2 && d.frames[2].w == 10;
    CHECK(rects, "3 segments (diagonal touching counts): %d", n);
    CHECK(atlas_segments(&d, atl, err, sizeof err) == 0, "again: none new");
    CHECK(!strcmp(d.image, "/assets/lcd.png") && d.w == 60, "its picture: %s", d.image);
    atlas_free(&d);
    CHECK(atlas_pack_all(dir) == 1, "every atlas of a world packed (not the cut one)");
    rmtree(dir);
    return SUITE_END();
}

// ---- tile maps ------------------------------------------------------------------------------------------------

int tests_tilemap(const char *pong) {
    tests_start("tilemap");
    int passed = 0, failed = 0;
    tmap m = { 0 };
    tmap_init(&m, 8, 6);
    CHECK(m.w == 8 && m.h == 6 && m.nlayers == 1 && tmap_get(&m, 0, 0, 0) == TMAP_NONE && tmap_get(&m, 0, 8, 0) == TMAP_OUT, "a new map: one empty layer");
    tmap_stamp st;
    tmap_stamp_of(&st, 17, 34, 16);        // (tiles 17, 18 over 33, 34: a 2 x 2 block)
    CHECK(st.w == 2 && st.h == 2 && st.cells[0] == 17 && st.cells[1] == 18 && st.cells[2] == 33 && st.cells[3] == 34, "a stamp from the tileset: a block");
    CHECK(tmap_paint(&m, 0, 7, 5, &st) && tmap_get(&m, 0, 7, 5) == 17 && !tmap_paint(&m, 0, 7, 5, &st), "painted (what's off the map: not), once");
    tmap_stamp one = { 1, 1, { 3 } };
    tmap_rect(&m, 0, 0, 0, 2, 1, &one);
    CHECK(tmap_get(&m, 0, 2, 1) == 3 && tmap_get(&m, 0, 3, 1) == TMAP_NONE, "a rect");
    CHECK(tmap_fill(&m, 0, 4, 3, 9) == 8 * 6 - 6 - 1 && tmap_get(&m, 0, 0, 5) == 9 && tmap_get(&m, 0, 0, 0) == 3, "a fill: the empty cells touching");
    tmap_rect(&m, 0, 0, 0, 7, 5, NULL);
    CHECK(tmap_get(&m, 0, 7, 5) == TMAP_NONE, "a rect erases");
    // auto-tiles: water (64.., 47 of them) on grass
    tmap_default_autos(&m);
    tmap_rect(&m, 0, 0, 0, 7, 5, &(tmap_stamp){ 1, 1, { 0 } });
    tmap_set(&m, 0, 3, 3, 64);
    tmap_autotile(&m, 0, -1, -1, -1, -1);
    CHECK(tmap_get(&m, 0, 3, 3) == 64, "a lone water cell: the first of its kind (no neighbours)");
    tmap_rect(&m, 0, 2, 2, 4, 4, &(tmap_stamp){ 1, 1, { 64 } });
    tmap_autotile(&m, 0, -1, -1, -1, -1);
    CHECK(tmap_get(&m, 0, 3, 3) == 64 + 46 && tmap_auto_of(&m, tmap_get(&m, 0, 2, 2)) && tmap_get(&m, 0, 2, 2) != tmap_get(&m, 0, 4, 4), "3 x 3: the middle all water round it (the last), the corners each their own");
    tmap_rect(&m, 0, 0, 0, 7, 5, &(tmap_stamp){ 1, 1, { 64 } });
    CHECK(tmap_autotile(&m, 0, -1, -1, -1, -1) > 0 && tmap_get(&m, 0, 0, 0) == 64 + 46, "off the map counts as the same");
    // layers, z, saving
    int k = tmap_add_layer(&m, "top");
    m.layers[0].z = 5; m.layers[0].has_z = true;
    int order[TMAP_LAYERS];
    tmap_order(&m, order);
    CHECK(k == 1 && order[0] == 1 && order[1] == 0, "drawn by z (then place)");
    tmap_set(&m, 1, 1, 1, 300);            // (a big index: 4 hex digits a cell)
    char dir[1024], f[1200], err[256];
    const char *pref = SDL_GetPrefPath("replay2", "tests");
    SDL_snprintf(dir, sizeof dir, "%s", pref ? pref : "./");
    SDL_snprintf(f, sizeof f, "%stest.tmap", dir);
    CHECK(tmap_save(&m, f), "saved");
    tmap r = { 0 };
    CHECK(tmap_load(&r, f, err, sizeof err) && r.w == 8 && r.nlayers == 2 && r.nautos == 4 && r.layers[0].z == 5 && r.layers[0].has_z && !r.layers[1].has_z, "read back: %s", err);
    bool same = true;
    for (int l = 0; l < 2; l++) for (int i = 0; i < 48; i++) same &= r.layers[l].cells[i] == m.layers[l].cells[i];
    CHECK(same && tmap_get(&r, 1, 1, 1) == 300, "the same cells (4 digits too)");
    tmap_resize(&r, 3, 10);
    CHECK(r.w == 3 && r.h == 10 && tmap_get(&r, 1, 1, 1) == 300 && tmap_get(&r, 0, 2, 9) == TMAP_NONE, "resized: the top left kept");
    tmap_remove_layer(&r, 1);
    tmap_remove_layer(&r, 0);
    CHECK(r.nlayers == 1, "a layer removed (never the last)");
    tmap c = { 0 };
    tmap_copy(&c, &m);
    tmap_set(&c, 0, 0, 0, 1);
    CHECK(tmap_get(&m, 0, 0, 0) == 64 + 46, "a copy is its own");
    remove(f);
    tmap_free(&c); tmap_free(&r); tmap_free(&m);
    // the island: read, and the world that draws it
    char island[1024];
    sibling(pong, "Island", island, sizeof island);
    SDL_snprintf(f, sizeof f, "%s/assets/island.tmap", island);
    CHECK(tmap_load(&m, f, err, sizeof err) && m.w == 40 && m.h == 26 && m.nlayers == 3 && tmap_get(&m, 0, 0, 0) == 9, "games/Island's map: %s", err);
    char ts[1400];
    tmap_tileset_file(&m, f, ts, sizeof ts);
    SDL_PathInfo info;
    CHECK(SDL_GetPathInfo(ts, &info), "its tileset beside it: %s", ts);
    tmap_free(&m);
    world *w = world_new();
    CHECK(world_load(w, island, err, sizeof err), "games/Island loads: %s", err);
    kinds kk = components_kinds(w);
    const c_tilemap *tm = world_get(w, world_at(w, "/objects/map"), kk.tilemap);
    CHECK(tm && !strcmp(world_str(w, tm->value), "/assets/island.tmap"), "its /objects/map has a tilemap");
    world_free(w);
    return SUITE_END();
}

// games/Hop: input actions (keys and pads), a tile map read and changed by systems (rp_tile, rp_set_tile,
// rp_map_move), its changes in the world (rewound, undone on Stop); collide.c2 through the console
static double tests__num(world *w, const char *path, const char *comp, const char *field) {
    const value *v = world_get_value(w, world_at(w, path), world_kind(w, comp, false));
    const value *f = v ? value_get(v, field) : NULL;
    return f && f->kind == V_NUM ? f->n : f && f->kind == V_BOOL ? f->b : -999;
}
int tests_hop(const char *pong) {
    tests_start("hop");
    int passed = 0, failed = 0;
    char err[512], dir[1024], out[256];
    sibling(pong, "Hop", dir, sizeof dir);
    world *w = world_new();
    CHECK(world_load(w, dir, err, sizeof err), "loading %s: %s", dir, err);
    code *c = code_new(w);
    for (int i = 0; i < code_count(c); i++) CHECK(code_at(c, i)->state == SYS_OK, "hop's %s compiles: %s", code_at(c, i)->name, code_at(c, i)->message);
    timeline *t = tl_new(w, c);
    world_commit(w, "play");
    uint32_t writes = world_writes(w);
    tl_begin(t);
    for (int i = 0; i < 60; i++) tl_tick(t);
    CHECK(tests__num(w, "/data/state", "round", "total") == 6, "the gems counted on the map's items layer: %g", tests__num(w, "/data/state", "round", "total"));
    CHECK(tests__num(w, "/data/state", "round", "on_ground") == 1, "the player fell onto the ground layer (y %g)", tests__num(w, "/data/state", "round", "y"));
    double y0 = tests__num(w, "/data/state", "round", "y"), x0 = tests__num(w, "/data/state", "round", "x");
    uint64_t h60 = world_hash(w);
    node_h map = world_at(w, "/objects/level");
    const value *tiles = world_get_value(w, map, world_kind(w, "tiles", false));
    const value *door = tiles ? value_get(tiles, "items:27,4") : NULL;
    CHECK(door && door->n == -1, "the door taken off the map (a change: its node's tiles component)");
    tl_key(t, "d", true, 1);                      // right (an action: config/actions.json5)
    for (int i = 0; i < 30; i++) tl_tick(t);
    CHECK(tests__num(w, "/data/state", "round", "x") > x0 + 20, "D: runs right (%g to %g)", x0, tests__num(w, "/data/state", "round", "x"));
    tl_key(t, "d", false, 1);
    tl_key(t, "pad a", true, 1);                  // jump, from a pad
    double top = 1e9;
    for (int i = 0; i < 20; i++) { tl_tick(t); double y = tests__num(w, "/data/state", "round", "y"); if (y < top) top = y; }
    tl_key(t, "pad a", false, 1);
    CHECK(top < y0 - 30, "the pad's A: jumps (%g up)", y0 - top);
    for (int i = 0; i < 60; i++) tl_tick(t);
    CHECK(tests__num(w, "/data/state", "round", "on_ground") == 1 && tests__num(w, "/data/state", "round", "y") == y0, "lands on the ground again");
    CHECK(code_eval(c, "int k = 0; rp_node *m = rp_node_at(w, \"/objects/level\"); for (int y = 0; y < 17; y++) for (int x = 0; x < 30; x++) k += rp_tile(m, \"items\", x, y) == 31; rp_set_int(rp_node_at(w, \"/data/state\"), \"test.gems\", k);", NODE_NONE, out, sizeof out)
          && tests__num(w, "/data/state", "test", "gems") == 6, "rp_tile (from the console): 6 gems on the items layer (%g)", tests__num(w, "/data/state", "test", "gems"));
    // a gem (13, 13: over the lava): the player put on it
    node_h st = world_at(w, "/data/state");
    int kr = world_kind(w, "round", false);
    value r = value_copy(world_get_value(w, st, kr));
    value_set(&r, "x", (value){ .kind = V_NUM, .n = -240 + 13 * 16 + 8 });
    value_set(&r, "y", (value){ .kind = V_NUM, .n = -136 + 13 * 16 + 8 });
    value_set(&r, "vy", (value){ .kind = V_NUM, .n = 0 });
    world_set_value(w, st, kr, &r);
    value_free(&r);
    tl_tick(t);
    CHECK(tests__num(w, "/data/state", "round", "gems") == 1, "a gem taken: %g", tests__num(w, "/data/state", "round", "gems"));
    CHECK(code_eval(c, "rp_tile(rp_node_at(w, \"/objects/level\"), \"items\", 13, 13)", NODE_NONE, out, sizeof out) && atoi(out) == -1, "its cell emptied (rp_set_tile): %s", out);
    for (int i = 0; i < 40; i++) tl_tick(t);   // (then down into the lava: the hazard layer)
    CHECK(tests__num(w, "/data/state", "round", "deaths") == 1, "lava: back to the start (deaths %g)", tests__num(w, "/data/state", "round", "deaths"));
    tl_seek(t, 60);
    CHECK(world_hash(w) == h60, "seek back to tick 60: the same world (the gem back on the map)");
    CHECK(code_eval(c, "rp_tile(rp_node_at(w, \"/objects/level\"), \"items\", 13, 13)", NODE_NONE, out, sizeof out) && atoi(out) == 31, "rewound: the gem's there (%s)", out);
    // collide.c2 (the console imports it)
    CHECK(code_eval(c, "collide_box_box(0, 0, 1, 1, 1.5, 0, 1, 1).depth", NODE_NONE, out, sizeof out) && atof(out) == 0.5, "collide_box_box: depth %s", out);
    CHECK(code_eval(c, "collide_box_box(0, 0, 1, 1, 1.5, 0, 1, 1).nx", NODE_NONE, out, sizeof out) && atof(out) == -1, "its normal: away from the other (%s)", out);
    CHECK(code_eval(c, "collide_circle_circle(0, 0, 1, 3, 0, 1).hit", NODE_NONE, out, sizeof out) && atoi(out) == 0, "two circles apart: %s", out);
    CHECK(code_eval(c, "collide_sweep_box_box(0, 0, 1, 1, 10, 0, 5, 0, 1, 1).t", NODE_NONE, out, sizeof out) && atof(out) == 0.3, "a sweep: touches 0.3 of the way (%s)", out);
    CHECK(code_eval(c, "collide_ray_circle(-5, 0, 5, 0, 0, 0, 1).t", NODE_NONE, out, sizeof out) && atof(out) == 0.4, "a ray into a circle: %s", out);
    CHECK(code_eval(c, "collide_nodes(rp_node_at(w, \"/objects/player\"), rp_node_at(w, \"/objects/sky\")).hit", NODE_NONE, out, sizeof out) && atoi(out) == 0, "a node without a shape: no hit (%s)", out);
    tl_end(t);
    world_undo(w);
    world_set_writes(w, writes);
    world *fresh = world_new();
    world_load(fresh, dir, err, sizeof err);
    CHECK(compare(w, fresh, world_root(w), world_root(fresh)) == 0, "Stop: hop as loaded (the map's changes, /input gone)");
    world_free(fresh);
    tl_free(t); code_free(c); world_free(w);
    return SUITE_END();
}

bool tests_file(const char *name, char *out, int cap) { return find_test_file(name, out, cap); }

// many copies of one mesh (instancing): 20 x 20 cubes on a plane, each its own colour and turn, in the sun
world *tests_scene_many(void) {
    world *w = tests_scene3d();
    kinds k = components_kinds(w);
    node_h cam = world_at(w, "/view");
    const char *drop[] = { "/view/cube", "/view/ball", "/view/ring" };   // (the floor stays)
    for (int i = 0; i < 3; i++) world_remove(w, world_at(w, drop[i]));
    for (int z = 0; z < 20; z++)
        for (int x = 0; x < 20; x++) {
            char name[32];
            SDL_snprintf(name, sizeof name, "c%d_%d", x, z);
            node_h n = world_child(w, cam, name, true);
            c_transform3d *t = world_add(w, n, k.transform3d);
            t->x = (x - 9.5f) * 0.28f; t->z = (z - 9.5f) * 0.28f; t->y = 0.1f + 0.08f * (float)((x * 7 + z * 3) % 5);
            t->ry = (float)(x + z) * 0.3f; t->s = 0.18f;
            c_mesh *m = world_add(w, n, k.mesh);
            m->value = world_intern(w, "cube");
            m->texture = world_intern(w, "");
            uint8_t c[4] = { (uint8_t)(60 + x * 9), (uint8_t)(80 + z * 8), (uint8_t)(200 - x * 4), 255 };
            memcpy(m->color, c, 4);
        }
    world_commit(w, "many");
    return w;
}

// tests_scene3d and a cube behind its camera, past the sun's box: left out (culled), the picture the same
world *tests_scene_culled(void) {
    world *w = tests_scene3d();
    kinds k = components_kinds(w);
    node_h n = world_child(w, world_at(w, "/view"), "behind", true);
    c_transform3d *t = world_add(w, n, k.transform3d);
    t->x = 6; t->y = 8; t->z = 30; t->s = 1;
    c_mesh *m = world_add(w, n, k.mesh);
    m->value = world_intern(w, "cube");
    m->texture = world_intern(w, "");
    uint8_t c[4] = { 255, 0, 255, 255 };
    memcpy(m->color, c, 4);
    world_commit(w, "behind");
    return w;
}

// tests_scene3d with debug lines (editor/engine/debug.h): the axes at the floor's middle and a box round the ball (3D),
// a cross over the picture (2D). They stay until debug_clear (a tick)
#include "../engine/debug.h"
world *tests_scene_debug(void) {
    world *w = tests_scene3d();
    debug_clear();
    const uint8_t red[4] = { 255, 60, 60, 255 }, green[4] = { 60, 255, 60, 255 }, blue[4] = { 80, 120, 255, 255 }, yellow[4] = { 255, 230, 60, 255 };
    const float o[3] = { 0, 0.01f, 0 }, x[3] = { 2, 0.01f, 0 }, y[3] = { 0, 2, 0 }, z[3] = { 0, 0.01f, 2 };
    debug_line3(o, x, red); debug_line3(o, y, green); debug_line3(o, z, blue);
    float c[3] = { 1.2f, 0.5f, -0.5f }, h = 0.55f;   // (the ball: a box of 12 edges round it)
    for (int a = 0; a < 3; a++)
        for (int k = 0; k < 4; k++) {
            float p[3], q[3];
            for (int i = 0; i < 3; i++) { float s = i == a ? -1 : ((k >> (i < a ? i : i - 1)) & 1) ? 1 : -1; p[i] = c[i] + s * h; q[i] = c[i] + (i == a ? h : s * h); }
            debug_line3(p, q, yellow);
        }
    debug_line2(-120, -120, 120, 120, yellow);
    debug_line2(-120, 120, 120, -120, yellow);
    return w;
}

// tests_scene3d with a 3D material (editor/tests/stripes3d.frag on the ball: 6 stripes) and blends (the cube added, the
// ring multiplied); the assets' folder: the one holding editor/tests/
world *tests_scene_material3d(void) {
    world *w = tests_scene3d();
    char err[128];
    value v;
    int km = world_kind(w, "material", true), kb = world_kind(w, "blend", true);
    node_h ball = world_at(w, "/view/ball"), cube = world_at(w, "/view/cube"), ring = world_at(w, "/view/ring");
    value_parse("{ shader: \"/editor/tests/stripes3d.frag\", params: [6] }", &v, err, sizeof err);
    world_attach(w, ball, km); world_set_value(w, ball, km, &v); value_free(&v);
    v = value_str("add");
    world_attach(w, cube, kb); world_set_value(w, cube, kb, &v); value_free(&v);
    v = value_str("multiply");            // (the ring solid here: a wireframe is drawn plain)
    world_attach(w, ring, kb); world_set_value(w, ring, kb, &v); value_free(&v);
    kinds k = components_kinds(w);
    c_mesh rm = *(const c_mesh *)world_get(w, ring, k.mesh);
    rm.wire = false;
    world_set(w, ring, k.mesh, 3, &rm.wire);
    world_commit(w, "materials");
    return w;
}

// games/Snake: events between systems (rp_emit, on_event), savegames (rp_save, rp_load: a test folder for them,
// code_saves), sprite animation (the apple's anim), TrueType text (its HUD's font)
#include "../engine/font.h"
static void snake_put(world *w, const char *comp, const char *json) {   // (a component of /data/state, as JSON)
    char err[128];
    value v;
    if (!value_parse(json, &v, err, sizeof err)) return;
    node_h st = world_at(w, "/data/state");
    int k = world_kind(w, comp, true);
    world_attach(w, st, k);
    world_set_value(w, st, k, &v);
    value_free(&v);
}
int tests_snake(const char *pong) {
    tests_start("snake");
    int passed = 0, failed = 0;
    char err[512], dir[1024], saves[1200], file[1300];
    sibling(pong, "Snake", dir, sizeof dir);
    SDL_snprintf(saves, sizeof saves, "%sreplay_test_saves/", SDL_GetUserFolder(SDL_FOLDER_HOME) ? "" : "");
    { const char *tmp = SDL_getenv("TMPDIR"); if (!tmp) tmp = SDL_getenv("TEMP"); SDL_snprintf(saves, sizeof saves, "%s/replay_test_saves/", tmp ? tmp : "."); }
    SDL_snprintf(file, sizeof file, "%ssaves/best.json5", saves);
    world *w = world_new();
    CHECK(world_load(w, dir, err, sizeof err), "loading %s: %s", dir, err);
    code *c = code_new(w);
    code_saves(c, saves);
    for (int i = 0; i < code_count(c); i++) CHECK(code_at(c, i)->state == SYS_OK, "snake's %s compiles: %s", code_at(c, i)->name, code_at(c, i)->message);
    timeline *t = tl_new(w, c);
    world_commit(w, "play");
    tl_begin(t);
    tl_tick(t);
    CHECK(tests__num(w, "/data/state", "snake", "alive") == 1 && world_at(w, "/objects/snake/s3").idx && !world_at(w, "/objects/snake/s4").idx, "a game started: 4 cells, a node each");
    CHECK(tests__num(w, "/data/best", "score", "value") == 0, "no best yet (none saved: rp_load says so)");
    // an apple just ahead: eaten (the snake: 16..13, 12, going right)
    snake_put(w, "apple", "{ x: 17, y: 12 }");
    for (int i = 0; i < 8; i++) tl_tick(t);
    CHECK(tests__num(w, "/data/state", "snake", "score") == 1, "an apple eaten: score %g", tests__num(w, "/data/state", "snake", "score"));
    node_h hud = world_at(w, "/objects/hud/score");
    value tx = hud.idx ? world_to_value(w, hud, world_kind(w, "text", false)) : (value){ 0 };
    const value *t0 = value_get(&tx, "value");
    CHECK(t0 && t0->kind == V_STR && !strcmp(t0->s, "score 1"), "the hud says so (%s)", t0 && t0->kind == V_STR ? t0->s : "?");
    value_free(&tx);
    for (int i = 0; i < 60; i++) tl_tick(t);
    CHECK(world_at(w, "/objects/snake/s5").idx, "longer: 6 cells");
    // into the wall: "died" heard by the score system, the best saved
    for (int i = 0; i < 400 && tests__num(w, "/data/state", "snake", "alive") == 1; i++) tl_tick(t);
    CHECK(tests__num(w, "/data/state", "snake", "over") == 1, "into the right wall: over");
    CHECK(tests__num(w, "/data/best", "score", "value") == 1, "the score system heard \"died\" (an event): best %g", tests__num(w, "/data/best", "score", "value"));
    char *saved = SDL_LoadFile(file, NULL);
    CHECK(saved && strstr(saved, "\"/data/best\"") && strstr(saved, "value: 1"), "rp_save wrote it: %s", saved ? saved : file);
    SDL_free(saved);
    tl_end(t);
    world_undo(w);
    // played again: the best read back (rp_load) before anything's eaten
    tl_begin(t);
    tl_tick(t); tl_tick(t);
    CHECK(tests__num(w, "/data/best", "score", "value") == 1, "a new play: the best read back (%g)", tests__num(w, "/data/best", "score", "value"));
    char out[256];
    CHECK(code_eval(c, "rp_saved(w, \"best\") && !rp_saved(w, \"nothing\")", NODE_NONE, out, sizeof out) && atoi(out) == 1, "rp_saved: %s", out);
    expect_begin();
    CHECK(code_eval(c, "rp_save(w, \"../x\", \"/data\")", NODE_NONE, out, sizeof out) && atoi(out) == 0, "a slot with a path in it: refused (%s)", out);
    expect_end();
    tl_end(t);
    world_undo(w);
    // the apple's frames (draw2d_anim): big, big, small at 6 a second
    node_h apple = world_at(w, "/objects/apple");
    const value *an = world_get_value(w, apple, world_kind(w, "anim", false));
    const char *f0 = draw2d_anim(an, 0.1), *f2 = draw2d_anim(an, 0.4), *f3 = draw2d_anim(an, 0.55);
    CHECK(f0 && f2 && f3 && !strcmp(f0, "big") && !strcmp(f2, "small") && !strcmp(f3, "big"), "anim: %s, %s, %s", f0 ? f0 : "-", f2 ? f2 : "-", f3 ? f3 : "-");
    value once;
    value_parse("{ frames: [\"a\", \"b\"], fps: 10, loop: false, start: 1 }", &once, err, sizeof err);
    const char *o1 = draw2d_anim(&once, 0.5), *o2 = draw2d_anim(&once, 9);
    CHECK(o1 && o2 && !strcmp(o1, "a") && !strcmp(o2, "b"), "anim, once: the first before it starts, the last after (%s, %s)", o1 ? o1 : "-", o2 ? o2 : "-");
    value_free(&once);
    // text.align: the node's x its middle ("center") or its right end; picked there (8x8 font: 5 letters, 40 units)
    {
        world *tw = world_new();
        kinds tk = components_kinds(tw);
        node_h a = world_child(tw, world_root(tw), "hello", true);
        world_add(tw, a, tk.transform);
        c_text *tt = world_add(tw, a, tk.text);
        tt->value = world_intern(tw, "HELLO"); tt->size = 1;
        draw2d_view dv = { 0 };
        node_h left = draw2d_pick(tw, &dv, 640, 480, 320 - 15, 244);   // (15 units left of its x)
        tt->align = world_intern(tw, "center");
        node_h mid = draw2d_pick(tw, &dv, 640, 480, 320 - 15, 244), mid2 = draw2d_pick(tw, &dv, 640, 480, 320 + 25, 244);
        tt->align = world_intern(tw, "right");
        node_h right = draw2d_pick(tw, &dv, 640, 480, 320 - 35, 244);
        CHECK(!left.idx && mid.idx == a.idx && !mid2.idx && right.idx == a.idx, "text.align: left of its x only when centred or right-aligned");
        world_free(tw);
    }
    // the HUD's font, laid out (no renderer: no picture, the quads all the same)
    assets *as = assets_new(NULL, dir);
    font *fn = font_get(as, "/assets/Inter-Medium.ttf", 24);
    font_quad q[64];
    float fw = 0, fh = 0;
    int nq = fn ? font_layout(fn, "Snake é", q, 64, &fw, &fh) : 0;
    CHECK(fn && nq == 6, "TrueType: \"Snake é\": %d glyphs drawn (the space: none)", nq);
    CHECK(fw > 60 && fw < 110 && fh > 20 && fh < 40, "its size at 24 px: %g x %g", fw, fh);
    CHECK(nq == 6 && q[1].x0 > q[0].x0 && q[5].u1 > q[5].u0, "left to right, each its glyph in the picture");
    expect_begin();
    CHECK(!font_get(as, "/assets/nothing.ttf", 24), "a font that isn't there: none (logged)");
    expect_end();
    assets_free(as);
    tl_free(t); code_free(c); world_free(w);
    SDL_RemovePath(file);
    SDL_snprintf(file, sizeof file, "%ssaves", saves); SDL_RemovePath(file);
    SDL_RemovePath(saves);
    return SUITE_END();
}

// ---- animation: skins, clips, blend shapes (editor/engine/meshes.c), games/Kgirls3d ----------------------------------
#include "../engine/meshes.h"
static bool pose_at(const mesh_data *m, const char *clip, float t, int v, const char *morph, float mw, const char *clip2, float t2, float w2, float out[3]) {
    rd_vtx3 *o = malloc(sizeof *o * (size_t)m->nv);
    float ms[256];
    for (int i = 0; i < 256; i++) ms[i] = NAN;
    int k = morph ? mesh_morph_index(m, morph) : -1;
    if (k >= 0) ms[k] = mw;
    mesh_pose_in in = { mesh_clip_index(m, clip), t, false, clip2 ? mesh_clip_index(m, clip2) : -1, t2, w2, false, ms };
    bool ok = o && v < m->nv && mesh_pose(m, &in, o, NULL);
    if (ok) memcpy(out, o[v].p, 12);
    free(o);
    return ok;
}
static bool near3(const float a[3], float x, float y, float z, float eps) { return fabsf(a[0] - x) < eps && fabsf(a[1] - y) < eps && fabsf(a[2] - z) < eps; }
int tests_anim(const char *pong) {
    tests_start("anim");
    int passed = 0, failed = 0;
    char err[512], note[256], dir[1024], file[1200], out[256];
    float a[3], b[3], c3[3];
    mesh_data m;
    // a skin (games/Viewer/assets/arm.glb): a 2 m post, two joints, "bend": the lower one 90 degrees about z in 1 s
    sibling(pong, "Viewer", dir, sizeof dir);
    SDL_snprintf(file, sizeof file, "%s/assets/arm.glb", dir);
    CHECK(mesh_file(file, &m, err, sizeof err, note, sizeof note) && m.anim && m.nv == 48 && m.anim->njoints == 2 && m.anim->nclips == 1,
          "arm.glb: 48 vertices, 2 joints, a clip (%s)", err);
    CHECK(pose_at(&m, "bend", 1, 44, NULL, 0, NULL, 0, 0, a) && near3(a, -1, 0.88f, -0.12f, 1e-3f), "bent: the tip at %.4f %.4f %.4f", a[0], a[1], a[2]);
    CHECK(pose_at(&m, "bend", 0.5f, 44, NULL, 0, NULL, 0, 0, b) && fabsf(b[0] + 0.792f) < 2e-3f && fabsf(b[1] - 1.6223f) < 2e-3f, "half way: %.4f %.4f", b[0], b[1]);
    CHECK(pose_at(&m, "nothing", 0, 44, NULL, 0, "bend", 1, 0.5f, c3) && near3(c3, b[0], b[1], b[2], 1e-4f), "blended: the rest pose and 90 degrees, half each: 45 (%.4f %.4f)", c3[0], c3[1]);
    CHECK(mesh_clip_index(&m, "1") == 0 && mesh_clip_index(&m, "2") == -1, "a clip by its number");
    mesh_data_free(&m);
    // blend shapes (blob.glb): "puff" (its top up 0.5 m), "squash" (its sides out 0.25 m), "breathe" (puff 0, 1, 0 in 2 s)
    SDL_snprintf(file, sizeof file, "%s/assets/blob.glb", dir);
    CHECK(mesh_file(file, &m, err, sizeof err, note, sizeof note) && m.anim && m.anim->nmorphs == 2 && m.anim->njoints == 0 && m.anim->nclips == 1, "blob.glb: 2 blend shapes, a clip (%s)", err);
    CHECK(pose_at(&m, "breathe", 1, 9, NULL, 0, NULL, 0, 0, a) && fabsf(a[1] - 1) < 1e-4f, "puffed at 1 s: %.4f", a[1]);
    CHECK(pose_at(&m, "breathe", 0.5f, 9, NULL, 0, NULL, 0, 0, a) && fabsf(a[1] - 0.75f) < 1e-4f, "half at 0.5 s: %.4f", a[1]);
    CHECK(pose_at(&m, "breathe", 0, 8, "squash", 1, NULL, 0, 0, a) && fabsf(a[0] + 0.75f) < 1e-4f && fabsf(a[2] - 0.75f) < 1e-4f, "squash set by hand: %.4f %.4f", a[0], a[2]);
    mesh_data_free(&m);
    // FBX (ufbx): kgirls01, skinned, 10 blend shapes on her face, one take cut into clips by its animlist.txt
    sibling(pong, "Kgirls3d", dir, sizeof dir);
    SDL_snprintf(file, sizeof file, "%s/assets/kgirl/kgirls01.fbx", dir);
    Uint64 t0 = SDL_GetTicksNS();
    bool kg = mesh_file(file, &m, err, sizeof err, note, sizeof note);
    double ms = (SDL_GetTicksNS() - t0) / 1e6;
    CHECK(kg && m.anim && m.nv == 9426 && m.anim->njoints == 34 && m.anim->nbinds == 35 && m.anim->nmorphs == 10 && m.tw == 1024,
          "kgirls01.fbx: %d vertices, %d joints, %d blend shapes, its picture %dx%d (%.0f ms) %s", m.nv, kg && m.anim ? m.anim->njoints : 0, kg && m.anim ? m.anim->nmorphs : 0, m.tw, m.th, ms, err);
    CHECK(kg && m.anim && m.anim->nclips == 27 && !strcmp(m.anim->clips[0].name, "Take 001") && mesh_clip_index(&m, "Kick x3") == 11 && m.anim->clips[11].loops,
          "27 clips: the take and its animlist's 26 (\"Kick x3 (Loop)\": loops)");
    CHECK(kg && fabsf(m.anim->clips[mesh_clip_index(&m, "Run")].duration - 19 / 30.0f) < 1e-4f, "Run: 19 frames at 30 a second");
    CHECK(kg && pose_at(&m, "Run", 0.1f, 100, NULL, 0, NULL, 0, 0, a) && pose_at(&m, "Take 001", 66 / 30.0f + 0.1f, 100, NULL, 0, NULL, 0, 0, b) && near3(a, b[0], b[1], b[2], 1e-5f),
          "Run at 0.1 s: the take at frame 66, plus 0.1 s");
    CHECK(kg && m.lo[1] > -0.05f && m.hi[1] > 0.8f && m.hi[1] < 2, "meters, y up: %.2f m tall", m.hi[1] - m.lo[1]);
    float d1 = 0, d2 = 0;
    if (kg && pose_at(&m, "Idle", 0, 7427, "mouthO", 0, NULL, 0, 0, a) && pose_at(&m, "Idle", 0, 7427, "mouthO", 1, NULL, 0, 0, b) && pose_at(&m, "Idle", 0, 7427, "Face01_mouthO", 0.5f, NULL, 0, 0, c3))
        for (int i = 0; i < 3; i++) { d1 += fabsf(a[i] - b[i]); d2 += fabsf(a[i] - c3[i]); }
    CHECK(d1 > 0.03f && fabsf(d2 * 2 - d1) < 1e-4f, "mouthO moves her mouth (%.3f m), half of it half the way", d1);
    CHECK(kg && pose_at(&m, "Take 001", 0, 7427, NULL, 0, NULL, 0, 0, a) && pose_at(&m, "Take 001", 10, 7427, NULL, 0, NULL, 0, 0, b) && (a[0] != b[0] || a[1] != b[1]), "the take moves her face too");
    if (kg) mesh_data_free(&m);
    // the game: her controller (FWK's) runs her with the stick and plays the take's run frames
    world *w = world_new();
    CHECK(world_load(w, dir, err, sizeof err), "loading %s: %s", dir, err);
    code *c = code_new(w);
    for (int i = 0; i < code_count(c); i++) CHECK(code_at(c, i)->state == SYS_OK, "kgirls3d's %s compiles: %s", code_at(c, i)->name, code_at(c, i)->message);
    timeline *t = tl_new(w, c);
    world_commit(w, "play");
    tl_begin(t);
    for (int i = 0; i < 30; i++) tl_tick(t);
    CHECK(tests__num(w, "/data/state", "girl", "frame") <= 59, "standing: the idle frames (%g)", tests__num(w, "/data/state", "girl", "frame"));
    tl_key(t, "up", true, 1);
    for (int i = 0; i < 60; i++) tl_tick(t);
    double f = tests__num(w, "/data/state", "girl", "frame"), gz = tests__num(w, "/data/state", "girl", "z"), gx = tests__num(w, "/data/state", "girl", "x");
    CHECK(f >= 65 && f <= 85, "running: the run frames (%g)", f);
    CHECK(sqrt(gx * gx + gz * gz) > 2, "away from the camera: %.2f m (%.2f, %.2f)", sqrt(gx * gx + gz * gz), gx, gz);
    CHECK(fabs(tests__num(w, "/objects/view/girl", "animator", "t") - f / 30) < 1e-9, "her animator's t: the frame / 30");
    tl_key(t, "up", false, 1);
    tl_key(t, "z", true, 1);
    double top = 0;
    for (int i = 0; i < 50; i++) { tl_tick(t); top = fmax(top, tests__num(w, "/data/state", "girl", "y")); }
    tl_key(t, "z", false, 1);
    CHECK(top > 2.5 && top <= 3.0001, "Z: a jump, 3 m up (%.2f)", top);
    CHECK(code_eval(c, "rp_clips(rp_node_at(w, \"/objects/view/girl\"))", NODE_NONE, out, sizeof out) && atoi(out) == 27, "rp_clips: %s", out);
    CHECK(code_eval(c, "rp_clip_length(rp_node_at(w, \"/objects/view/girl\"), \"Run\")", NODE_NONE, out, sizeof out) && fabs(atof(out) - 19 / 30.0) < 1e-4, "rp_clip_length: %s", out);
    CHECK(code_eval(c, "rp_clip(rp_node_at(w, \"/objects/view/girl\"), 2) && !rp_clip(rp_node_at(w, \"/objects/view/girl\"), 27)", NODE_NONE, out, sizeof out) && atoi(out) == 1, "rp_clip: by number, none past the end");
    // rp_project3d: the point the camera looks at, in the middle of its picture (its node at 0, 4)
    CHECK(code_eval(c, "rp_node *v = rp_node_at(w, \"/objects/view\"); double x, y; bool s = rp_project3d(w, \"/objects/view\", rp_num(v, \"camera3d.at[0]\"), rp_num(v, \"camera3d.at[1]\"), rp_num(v, \"camera3d.at[2]\"), &x, &y); rp_set_num(rp_node_at(w, \"/data/state\"), \"test.x\", x); rp_set_num(rp_node_at(w, \"/data/state\"), \"test.y\", y); rp_set_bool(rp_node_at(w, \"/data/state\"), \"test.seen\", s);", NODE_NONE, out, sizeof out)
          && fabs(tests__num(w, "/data/state", "test", "x")) < 1e-3 && fabs(tests__num(w, "/data/state", "test", "y") - 4) < 1e-3 && tests__num(w, "/data/state", "test", "seen") == 1,
          "rp_project3d: what it looks at, in its middle (%g, %g)", tests__num(w, "/data/state", "test", "x"), tests__num(w, "/data/state", "test", "y"));
    CHECK(code_eval(c, "double x, y; rp_project3d(w, \"/objects/view\", 0, -1000, 0, &x, &y)", NODE_NONE, out, sizeof out) && atoi(out) == 0, "far below the floor: not in the picture");
    // her skeleton (rp_joints, rp_joint): 34 joints, posed where she is
    CHECK(code_eval(c, "rp_joints(rp_node_at(w, \"/objects/view/girl\"))", NODE_NONE, out, sizeof out) && atoi(out) == 34, "rp_joints: %s", out);
    CHECK(code_eval(c, "rp_node *g = rp_node_at(w, \"/objects/view/girl\"); int away = 0, roots = 0; for (int j = 0; j < rp_joints(g); j++) { double x, y, z; int p = rp_joint(g, j, &x, &y, &z); roots += p == -1; away += fabs(x - rp_num(g, \"transform3d.x\")) > 1.5 || fabs(z - rp_num(g, \"transform3d.z\")) > 1.5 || y - rp_num(g, \"transform3d.y\") < -0.2 || y - rp_num(g, \"transform3d.y\") > 2.2; } rp_set_int(rp_node_at(w, \"/data/state\"), \"test.roots\", roots); rp_set_int(rp_node_at(w, \"/data/state\"), \"test.away\", away);", NODE_NONE, out, sizeof out)
          && tests__num(w, "/data/state", "test", "roots") == 1 && tests__num(w, "/data/state", "test", "away") == 0,
          "rp_joint: one root, every joint near her (%g roots, %g away) %s", tests__num(w, "/data/state", "test", "roots"), tests__num(w, "/data/state", "test", "away"), out);
    CHECK(code_eval(c, "rp_joint(rp_node_at(w, \"/objects/view/girl\"), 34, 0, 0, 0)", NODE_NONE, out, sizeof out) && atoi(out) == -2, "no joint 34: -2");
    // her face: X punches, she yells (her animator's blend shapes)
    tl_key(t, "x", true, 1);
    for (int i = 0; i < 3; i++) tl_tick(t);
    tl_key(t, "x", false, 1);
    node_h gn = world_at(w, "/objects/view/girl");
    value an = world_to_value(w, gn, world_kind(w, "animator", false));
    const value *mo = value_get(&an, "morphs"), *yell = mo ? value_get(mo, "mouthyell") : NULL;
    CHECK(yell && yell->kind == V_NUM && yell->n == 1 && tests__num(w, "/data/state", "girl", "face") == 1, "X: a punch, and her yell (animator.morphs)");
    value_free(&an);
    for (int i = 0; i < 60; i++) tl_tick(t);
    an = world_to_value(w, gn, world_kind(w, "animator", false));
    mo = value_get(&an, "morphs");
    CHECK(mo && mo->kind == V_OBJ && (mo->count == 0 || value_get(mo, "eyesclose")), "the punch over: the take's face again (or a blink)");
    value_free(&an);
    tl_end(t);
    world_undo(w);
    tl_free(t); code_free(c); world_free(w);
    // the model viewer's playback keys: ] faster, . a frame on (paused), , a frame back; . [ ] each a key of its own
    sibling(pong, "Viewer", dir, sizeof dir);
    w = world_new();
    CHECK(world_load(w, dir, err, sizeof err), "loading %s: %s", dir, err);
    node_h model = world_at(w, "/objects/view/model");
    kinds k = components_kinds(w);
    char glb[1200];
    SDL_snprintf(glb, sizeof glb, "file:%s/assets/arm.glb", dir);
    uint32_t mv = world_intern(w, glb);
    world_set(w, model, k.mesh, 0, &mv);
    c = code_new(w);
    for (int i = 0; i < code_count(c); i++) CHECK(code_at(c, i)->state == SYS_OK, "viewer's %s compiles: %s", code_at(c, i)->name, code_at(c, i)->message);
    t = tl_new(w, c);
    world_commit(w, "play");
    tl_begin(t);
    tl_tick(t);
    tl_key(t, "]", true, 1); tl_tick(t); tl_key(t, "]", false, 1); tl_tick(t);
    CHECK(tests__num(w, "/data/state", "state", "speed") == 2 && tests__num(w, "/data/state", "state", "paused") == 0, "]: twice as fast, still playing (speed %g)", tests__num(w, "/data/state", "state", "speed"));
    tl_key(t, ".", true, 1); tl_tick(t); tl_key(t, ".", false, 1);
    double t1 = tests__num(w, "/objects/view/model", "animator", "t");
    tl_tick(t); tl_tick(t);
    CHECK(tests__num(w, "/data/state", "state", "paused") == 1 && tests__num(w, "/objects/view/model", "animator", "t") == t1, ".: a frame on, paused (t %g stays)", t1);
    tl_key(t, ",", true, 1); tl_tick(t); tl_key(t, ",", false, 1);
    CHECK(fabs(tests__num(w, "/objects/view/model", "animator", "t") - (t1 - 1 / 30.0)) < 1e-6, ",: a frame back");
    tl_key(t, "b", true, 1); tl_tick(t); tl_key(t, "b", false, 1);
    const debug_line *dl;
    int ndl = debug_lines(&dl), over = 0;
    for (int i = 0; i < ndl; i++) over += dl[i].d3 && dl[i].over;
    CHECK(tests__num(w, "/data/state", "state", "bones") == 1 && over == 2 * 3 + 1, "B: its 2 joints' crosses and its bone, over the model (%d x-ray lines)", over);
    tl_end(t);
    world_undo(w);
    tl_free(t); code_free(c); world_free(w);
    debug_clear();
    return SUITE_END();
}

// animated meshes drawn (posed on the CPU): kgirls01 running (FBX: a skin, its picture), arm.glb bent, blob.glb's
// blend shapes; in tests_scene3d's light (its other meshes taken out). The paths: from the folder holding editor/tests/
world *tests_scene_anim(void) {
    world *w = tests_scene3d();
    kinds k = components_kinds(w);
    const char *drop[] = { "/view/cube", "/view/ball", "/view/ring" };
    for (int i = 0; i < 3; i++) world_remove(w, world_at(w, drop[i]));
    struct { const char *name, *mesh, *anim; float x, z, ry, s; } items[] = {
        { "kgirl", "/games/Kgirls3d/assets/kgirl/kgirls01.fbx", "{ clip: \"Run\", t: 0.3 }", -0.6f, 0.4f, 0.9f, 1.6f },
        { "arm", "/games/Viewer/assets/arm.glb", "{ clip: \"bend\", t: 0.5 }", 1.3f, -0.8f, 0, 0.6f },
        { "blob", "/games/Viewer/assets/blob.glb", "{ clip: \"breathe\", t: 1, morphs: { squash: 0.6 } }", 1.4f, 1.0f, 0.4f, 0.6f },
    };
    int ka = world_kind(w, "animator", true);
    k = components_kinds(w);
    for (int i = 0; i < 3; i++) {
        node_h n = world_child(w, world_at(w, "/view"), items[i].name, true);
        c_transform3d *t = world_add(w, n, k.transform3d);
        t->x = items[i].x; t->z = items[i].z; t->ry = items[i].ry; t->s = items[i].s;
        c_mesh *me = world_add(w, n, k.mesh);
        me->value = world_intern(w, items[i].mesh);
        me->texture = world_intern(w, "");
        uint8_t white[4] = { 255, 255, 255, 255 };
        memcpy(me->color, white, 4);
        value v;
        char err[128];
        value_parse(items[i].anim, &v, err, sizeof err);
        world_add(w, n, ka);
        world_set_value(w, n, ka, &v);
        value_free(&v);
    }
    world_commit(w, "animated");
    return w;
}

// ---- ui2d (editor/ui2d): culling, clipping, interaction (no GPU: the triangles it makes) -----------------------
#include "../ui2d/ui2d.h"
static bool tri_inside(const ui2d_vertex *v, int n, float x0, float y0, float x1, float y1) {
    for (int i = 0; i < n; i++) if (v[i].x < x0 - 0.01f || v[i].x > x1 + 0.01f || v[i].y < y0 - 0.01f || v[i].y > y1 + 0.01f) return false;
    return true;
}
// ---- editor/ux: our widgets, driven by a mouse and keys of our own (no window, no fonts) -------------------------
typedef struct uxt { float f, pos[3]; bool b; char name[64]; bool open; int picked; bool menu_open; } uxt;
static double uxt_t;
static void uxt_body(ux *x, uxt *d) {
    if (ux_group_begin(x, "comp", &d->open)) {
        ux_prop_float(x, "f", &d->f);
        ux_prop_vec(x, "pos", d->pos, 3);
        ux_prop_bool(x, "b", &d->b);
        ux_prop_text(x, "name", d->name, sizeof d->name);
        d->menu_open = ux_context(x, "rowmenu");
        if (ux_menu_begin(x, "rowmenu")) {
            if (ux_menu_item(x, "One", NULL)) d->picked = 1;
            if (ux_menu_sub_begin(x, "More")) {
                if (ux_menu_item(x, "Deep", NULL)) d->picked = 2;
                ux_menu_sub_end(x);
            }
            ux_menu_end(x);
        }
        ux_group_end(x);
    }
}
static void uxt_frame(ux *x, ui2d_ctx *u, uxt *d, float mx, float my, bool l, bool r) {
    ui2d_input in = { mx, my, true, { l, r, false }, 0, 0, uxt_t };
    uxt_t += 1 / 60.0;
    ui2d_begin(u, 400, 600, &in);
    ux_begin(x, u, (ui2d_rect){ 0, 0, 400, 600 }, uxt_t);
    uxt_body(x, d);
    ux_end(x);
    ui2d_end(u);
}
static void uxt_click(ux *x, ui2d_ctx *u, uxt *d, float mx, float my, bool right) {   // (hovered, pressed, let go)
    uxt_frame(x, u, d, mx, my, false, false);
    uxt_frame(x, u, d, mx, my, !right, right);
    uxt_frame(x, u, d, mx, my, false, false);
}
static void uxt_key(ux *x, SDL_Keycode k) { SDL_Event ev; memset(&ev, 0, sizeof ev); ev.type = SDL_EVENT_KEY_DOWN; ev.key.key = k; ux_event(x, &ev); }

int tests_ux(void) {
    tests_start("ux (editor/ux: the Inspector's widgets)");
    int passed = 0, failed = 0;
    ux *x = ux_new(NULL, NULL);
    ui2d_ctx *u = ui2d_new();
    ux_get_theme(x)->motion = 0;          // (no animations: each frame where it ends)
    uxt d = { 1, { 1, 2, 3 }, false, "old", true, 0, false };
    // rows: the group's header 0..24, then f 26, pos 50, b 74, name 98 (22 high, 2 apart); fields from x 160 to 380, the
    // revert arrow at 382..400
    for (int i = 0; i < 3; i++) uxt_frame(x, u, &d, 0, 590, false, false);
    // a number scrubbed: pressed on it and dragged right
    uxt_frame(x, u, &d, 200, 37, false, false);
    uxt_frame(x, u, &d, 200, 37, true, false);
    for (int k = 1; k <= 5; k++) uxt_frame(x, u, &d, 200 + k * 10, 37, true, false);
    uxt_frame(x, u, &d, 250, 37, false, false);
    CHECK(d.f > 5 && d.f < 6.5f, "a number dragged right 50 points: about 4.7 more (%g)", d.f);
    CHECK(!ux_wants_keyboard(x), "dragged, not clicked: no typing");
    // its revert arrow: the saved value back
    uxt_click(x, u, &d, 391, 37, false);
    CHECK(d.f == 1, "the revert arrow: the value it had (%g)", d.f);
    // clicked (not dragged): typed into
    uxt_click(x, u, &d, 220, 109, false);
    CHECK(ux_wants_keyboard(x), "a text field clicked: it has the keys");
    SDL_Event ev; memset(&ev, 0, sizeof ev);
    ev.type = SDL_EVENT_TEXT_INPUT; ev.text.text = "new name";
    CHECK(ux_event(x, &ev), "typed text: taken");
    uxt_frame(x, u, &d, 220, 109, false, false);
    CHECK(!strcmp(d.name, "old"), "not applied while typing (%s)", d.name);
    uxt_key(x, SDLK_RETURN);
    uxt_frame(x, u, &d, 220, 109, false, false);
    CHECK(!strcmp(d.name, "new name") && !ux_wants_keyboard(x), "Enter: applied (it was all chosen, so replaced), the keys free (%s)", d.name);
    // a number typed, Escape: nothing
    uxt_click(x, u, &d, 260, 61, false);  // (pos.y: the second of three)
    ev.text.text = "9";
    ux_event(x, &ev);
    uxt_key(x, SDLK_ESCAPE);
    uxt_frame(x, u, &d, 260, 61, false, false);
    CHECK(d.pos[1] == 2 && !ux_wants_keyboard(x), "Escape: nothing changes (%g)", d.pos[1]);
    uxt_click(x, u, &d, 260, 61, false);
    ux_event(x, &ev);
    uxt_key(x, SDLK_TAB);
    uxt_frame(x, u, &d, 0, 590, false, false);
    CHECK(d.pos[1] == 9 && d.pos[0] == 1 && d.pos[2] == 3, "a vector's y typed: only y (%g %g %g)", d.pos[0], d.pos[1], d.pos[2]);
    // the checkbox
    uxt_click(x, u, &d, 170, 85, false);
    CHECK(d.b, "a checkbox clicked: on");
    // saved: what they show now is their base (no arrows: a click there changes nothing)
    ux_saved(x);
    uxt_frame(x, u, &d, 0, 590, false, false);
    uxt_click(x, u, &d, 391, 85, false);
    CHECK(d.b && !strcmp(d.name, "new name"), "saved: nothing to revert to");
    // folded and unfolded: the fields keep their ids (a change still known, reverted)
    d.f = 3;
    uxt_frame(x, u, &d, 0, 590, false, false);
    uxt_click(x, u, &d, 100, 12, false);
    CHECK(!d.open, "the header clicked: folded");
    uxt_click(x, u, &d, 100, 12, false);
    CHECK(d.open, "again: open");
    uxt_click(x, u, &d, 391, 37, false);
    CHECK(d.f == 1, "a change made before folding: still reverted to the saved value (%g)", d.f);
    {                                     // numbers typed as expressions
        double r1 = 0, r2 = 0, r3 = 0;
        CHECK(ux_eval("0-1*2+3", &r1) && r1 == 1 && ux_eval("2^3^2", &r2) && r2 == 512 && ux_eval("max(2, -(3)) * (1 + .5)", &r3) && r3 == 3 && !ux_eval("2+", &r1),
              "expressions: 0-1*2+3 = %g, 2^3^2 = %g, max(2,-(3))*(1+.5) = %g, \"2+\" refused", r1, r2, r3);
    }
    // a right click on a row: its menu; a submenu opened by hovering, an item in it picked
    uxt_click(x, u, &d, 200, 109, true);
    CHECK(d.menu_open, "a right click on the row: its menu");
    // (the menu at the mouse: its filter row, then items from y 137, 22 each; "More" the second, its submenu beside: no room on
    //  the right of this 400-wide area, so on the left, x 38 to 198)
    uxt_frame(x, u, &d, 260, 113 + 24 + 22 + 11, false, false);
    uxt_frame(x, u, &d, 260, 113 + 24 + 22 + 11, false, false);
    uxt_frame(x, u, &d, 120, 113 + 24 + 22 + 11, false, false);
    uxt_frame(x, u, &d, 120, 113 + 24 + 22 + 11, true, false);
    uxt_frame(x, u, &d, 120, 113 + 24 + 22 + 11, false, false);
    uxt_frame(x, u, &d, 120, 113 + 24 + 22 + 11, false, false);   // (closed by the item, after ux_context had said open)
    CHECK(d.picked == 2 && !d.menu_open, "hovering \"More\": its submenu; \"Deep\" picked, the menus closed (%d)", d.picked);
    uxt_click(x, u, &d, 200, 109, true);
    uxt_click(x, u, &d, 20, 580, false);
    uxt_frame(x, u, &d, 20, 580, false, false);
    CHECK(!d.menu_open, "a click away: closed");
    ui2d_free(u);
    ux_free(x);
    return tests_end(!failed, NULL);
}

// ---- editor/ux/ux_code: the Code panel's editor, driven by keys and text of our own (no fonts: columns 13*0.6 wide)
#include "../ux/ux_code.h"
static ux_code_result uxc_frame(ux *x, ui2d_ctx *u, ux_code *c, char *buf, int cap, float mx, float my, bool l) {
    ui2d_input in = { mx, my, true, { l, false, false }, 0, 0, uxt_t };
    uxt_t += 1 / 60.0;
    ui2d_begin(u, 600, 400, &in);
    ux_begin(x, u, (ui2d_rect){ 0, 0, 600, 400 }, uxt_t);
    ux_code_opts o = { .lang = "c" };
    ux_code_result r = ux_code_show(x, c, (ui2d_rect){ 0, 0, 600, 400 }, buf, cap, &o);
    ux_end(x);
    ui2d_end(u);
    return r;
}
static void uxc_text(ux *x, const char *t) { SDL_Event ev; memset(&ev, 0, sizeof ev); ev.type = SDL_EVENT_TEXT_INPUT; ev.text.text = t; ux_event(x, &ev); }
static void uxc_key(ux *x, SDL_Keycode k, SDL_Keymod m) { SDL_Event ev; memset(&ev, 0, sizeof ev); ev.type = SDL_EVENT_KEY_DOWN; ev.key.key = k; ev.key.mod = m; ux_event(x, &ev); }
int tests_ux_code(void) {
    tests_start("ux code (the Code panel's editor: typing, indenting, undo, comments)");
    int passed = 0, failed = 0;
    ux *x = ux_new(NULL, NULL);
    ui2d_ctx *u = ui2d_new();
    ux_get_theme(x)->motion = 0;
    ux_code *c = ux_code_new();
    char buf[256] = "int f() {}";
    ux_code_result r = uxc_frame(x, u, c, buf, sizeof buf, 300, 300, false);
    CHECK(!r.focused && r.lines == 1, "drawn: one line, not focused (%d)", r.lines);
    uxc_frame(x, u, c, buf, sizeof buf, 300, 10, false);   // (a click in its text: the keys its)
    uxc_frame(x, u, c, buf, sizeof buf, 300, 10, true);
    r = uxc_frame(x, u, c, buf, sizeof buf, 300, 10, false);
    CHECK(r.focused && ux_wants_keyboard(x), "a click: it has the keys");
    uxc_key(x, SDLK_END, 0);
    uxc_key(x, SDLK_LEFT, 0);
    uxc_key(x, SDLK_RETURN, 0);
    r = uxc_frame(x, u, c, buf, sizeof buf, 300, 10, false);
    CHECK(!strcmp(buf, "int f() {\n    \n}") && r.line == 2 && r.column == 5, "Enter between {}: a level in, the } on its own line (\"%s\" %d:%d)", buf, r.line, r.column);
    uxc_text(x, "x"); uxc_text(x, "+"); uxc_text(x, "+");
    uxc_text(x, ";");
    uxc_frame(x, u, c, buf, sizeof buf, 300, 10, false);
    CHECK(!strcmp(buf, "int f() {\n    x++;\n}"), "typed (\"%s\")", buf);
    uxc_key(x, SDLK_Z, SDL_KMOD_CTRL);
    uxc_frame(x, u, c, buf, sizeof buf, 300, 10, false);
    CHECK(!strcmp(buf, "int f() {\n    \n}"), "Ctrl+Z: the typing undone, as one step (\"%s\")", buf);
    uxc_key(x, SDLK_Y, SDL_KMOD_CTRL);
    uxc_frame(x, u, c, buf, sizeof buf, 300, 10, false);
    CHECK(!strcmp(buf, "int f() {\n    x++;\n}"), "Ctrl+Y: again (\"%s\")", buf);
    uxc_key(x, SDLK_A, SDL_KMOD_CTRL);
    uxc_key(x, SDLK_SLASH, SDL_KMOD_CTRL);
    uxc_frame(x, u, c, buf, sizeof buf, 300, 10, false);
    CHECK(!strcmp(buf, "// int f() {\n    // x++;\n// }"), "Ctrl+/: the lines commented (\"%s\")", buf);
    uxc_key(x, SDLK_SLASH, SDL_KMOD_CTRL);
    uxc_key(x, SDLK_TAB, 0);
    uxc_frame(x, u, c, buf, sizeof buf, 300, 10, false);
    CHECK(!strcmp(buf, "    int f() {\n        x++;\n    }"), "again: uncommented; Tab: the lines a level in (\"%s\")", buf);
    uxc_key(x, SDLK_TAB, SDL_KMOD_SHIFT);
    uxc_key(x, SDLK_END, SDL_KMOD_CTRL);
    uxc_key(x, SDLK_UP, 0);
    uxc_key(x, SDLK_END, 0);
    uxc_key(x, SDLK_RETURN, 0);
    uxc_text(x, "}");
    uxc_frame(x, u, c, buf, sizeof buf, 300, 10, false);
    CHECK(!strcmp(buf, "int f() {\n    x++;\n}\n}"), "Shift+Tab: back; a } typed on a blank line: a level back (\"%s\")", buf);
    char small[24] = "abc";
    ux_code *c2 = ux_code_new();
    uxc_frame(x, u, c2, small, sizeof small, 300, 10, false);
    uxc_frame(x, u, c2, small, sizeof small, 300, 10, true);
    uxc_frame(x, u, c2, small, sizeof small, 300, 10, false);
    uxc_text(x, "0123456789012345678901234567890");
    r = uxc_frame(x, u, c2, small, sizeof small, 300, 10, false);
    CHECK(r.refused && !strcmp(small, "abc"), "too long for its buffer: refused whole (\"%s\")", small);
    uxc_frame(x, u, c2, small, sizeof small, 300, 10, false);
    uxc_frame(x, u, c2, small, sizeof small, 300, 10, false);
    ux_code_free(c2);
    ux_code_free(c);
    ui2d_free(u);
    ux_free(x);
    return tests_end(!failed, NULL);
}

int tests_ui2d(void) {
    tests_start("ui2d");
    int failed = 0;
    ui2d_ctx *u = ui2d_new();
    // a graph of 40,000 nodes (200 x 200, 220 apart), 640 x 480 shown: what's outside costs nothing
    ui2d_input in = { 0 };
    Uint64 t0 = SDL_GetTicksNS();
    ui2d_begin(u, 640, 480, &in);
    ui2d_push_transform(u, -3000, -2000, 1);
    int drawn = 0;
    for (int y = 0; y < 200; y++)
        for (int x = 0; x < 200; x++) {
            ui2d_rect r = { x * 220.0f, y * 140.0f, 180, 100 };
            if (!ui2d_visible(u, r)) continue;   // (a node outside: never submitted)
            drawn++;
            ui2d_rect_fill(u, r, 8, (ui2d_color){ 40, 44, 52, 255 });
            ui2d_rect_stroke(u, r, 8, 1.5f, (ui2d_color){ 120, 130, 150, 255 });
            ui2d_bezier(u, (ui2d_vec2){ r.x + 180, r.y + 50 }, (ui2d_vec2){ r.x + 210, r.y + 50 }, (ui2d_vec2){ r.x + 190, r.y + 190 }, (ui2d_vec2){ r.x + 220, r.y + 190 }, 2, (ui2d_color){ 230, 180, 60, 255 });
        }
    ui2d_pop_transform(u);
    ui2d_end(u);
    double ms = (SDL_GetTicksNS() - t0) / 1e6;
    ui2d_stats st = ui2d_get_stats(u);
    int nv = 0;
    const ui2d_vertex *v = ui2d_vertices(u, &nv);
    bool inside = tri_inside(v, nv, 0, 0, 640, 480);
    tests_note("  a 40,000-node graph: %d drawn, %d skipped, %d primitives (%d culled, %d triangles cut), %d vertices, %.2f ms",
               drawn, st.skipped, st.submitted, st.culled, st.cut, st.vertices, ms);
    if (drawn > 40 || st.skipped < 39900 || !inside || nv == 0) { tests_note("  the graph: not culled to the view"); failed++; }
    // a clip: a window's contents cut at its edge (exactly: every vertex inside it), a circle across it cut, one outside culled
    ui2d_begin(u, 300, 200, &in);
    bool shown = ui2d_push_clip(u, (ui2d_rect){ 50, 50, 100, 60 });
    ui2d_circle_fill(u, (ui2d_vec2){ 150, 80 }, 30, (ui2d_color){ 255, 0, 0, 255 });
    ui2d_rect_fill(u, (ui2d_rect){ 0, 0, 300, 200 }, 0, (ui2d_color){ 0, 255, 0, 255 });
    ui2d_circle_fill(u, (ui2d_vec2){ 260, 170 }, 20, (ui2d_color){ 0, 0, 255, 255 });
    bool hidden = !ui2d_push_clip(u, (ui2d_rect){ 200, 150, 50, 50 });
    ui2d_pop_clip(u);
    ui2d_pop_clip(u);
    ui2d_end(u);
    v = ui2d_vertices(u, &nv);
    st = ui2d_get_stats(u);
    if (!shown || !hidden || !tri_inside(v, nv, 50, 50, 150, 110) || st.culled != 1 || st.cut == 0) {
        tests_note("  the clip: shown %d, hidden %d, inside %d, %d culled, %d cut", shown, hidden, tri_inside(v, nv, 50, 50, 150, 110), st.culled, st.cut);
        failed++;
    }
    // interaction: the topmost item hovered (a frame late), pressed, dragged, clicked; a zoomed canvas's units
    ui2d_item a = { 0 }, b = { 0 };
    for (int f = 0; f < 6; f++) {
        in = (ui2d_input){ 75, 75, true, { f >= 2 && f <= 3 }, 0, 0, f * 0.016 };
        if (f >= 3) in.mouse_x = 95;     // (dragged 20 px)
        ui2d_begin(u, 300, 200, &in);
        ui2d_push_transform(u, 0, 0, 2);
        a = ui2d_interact(u, 1, (ui2d_rect){ 20, 20, 40, 40 });
        b = ui2d_interact(u, 2, (ui2d_rect){ 30, 30, 20, 20 });   // (over a: it's the one)
        if (f == 3 && !(b.dragging && fabsf(b.drag.x - 10) < 0.01f)) { tests_note("  dragging: %d, %.2f", b.dragging, b.drag.x); failed++; }
        if (f == 4 && !(b.released && !b.clicked)) { tests_note("  a drag isn't a click"); failed++; }
        ui2d_pop_transform(u);
        ui2d_end(u);
        if (f == 1 && (ui2d_hot(u) != 2 || a.hovered)) { tests_note("  the topmost: %llu", (unsigned long long)ui2d_hot(u)); failed++; }
    }
    in = (ui2d_input){ 75, 75, true, { true }, 0, 0, 1 };
    ui2d_begin(u, 300, 200, &in); ui2d_push_transform(u, 0, 0, 2); ui2d_interact(u, 1, (ui2d_rect){ 20, 20, 40, 40 }); b = ui2d_interact(u, 2, (ui2d_rect){ 30, 30, 20, 20 }); ui2d_end(u);
    in.down[0] = false;
    ui2d_begin(u, 300, 200, &in); ui2d_push_transform(u, 0, 0, 2); ui2d_interact(u, 1, (ui2d_rect){ 20, 20, 40, 40 }); b = ui2d_interact(u, 2, (ui2d_rect){ 30, 30, 20, 20 }); ui2d_end(u);
    if (!b.clicked || fabsf(b.mouse.x - 37.5f) > 0.01f) { tests_note("  a click: %d at %.2f", b.clicked, b.mouse.x); failed++; }
    ui2d_free(u);
    return tests_end(!failed, NULL);
}

// ui2d drawn by rd (256 x 256): shapes, gradients, strokes, Béziers, text (Inter, the engine's), a picture, a clip
// cutting a window's contents, a zoomed canvas; against editor/tests/render_ui2d.png
#include "../ui2d/ui2d_graph.h"

// a graph's frame for the tests: n nodes in a grid (one input pin, one output pin each: 2i + 1, 2i + 2), wired in a
// chain, or only the links given
typedef struct tg_node { float x, y; } tg_node;
static void tg_frame(ui2d_graph *g, ui2d_ctx *u, ui2d_input in, ui2d_graph_view *v, tg_node *nodes, int n, const int *links, int nl) {
    ui2d_begin(u, 800, 600, &in);
    ui2d_graph_begin(g, u, (ui2d_rect){ 0, 0, 800, 600 }, v, NULL, NULL);
    for (int i = 0; i < n; i++) {
        ui2d_graph_node_begin(g, (uint64_t)i + 1, &nodes[i].x, &nodes[i].y, "node", 160);
        ui2d_graph_input(g, 2 * i + 1, "in", 1);
        ui2d_graph_output(g, 2 * i + 2, "out", 1);
        ui2d_graph_node_end(g);
    }
    if (links) for (int l = 0; l < nl; l++) ui2d_graph_link(g, l + 1, links[2 * l], links[2 * l + 1]);
    else for (int i = 0; i + 1 < n; i++) ui2d_graph_link(g, i + 1, 2 * i + 2, 2 * (i + 1) + 1);
    ui2d_graph_end(g);
    ui2d_end(u);
}

static const char *uxm_frame(ux *x, ui2d_ctx *u, const char *md, float mx, float my, bool l, float *height) {
    ui2d_input in = { mx, my, true, { l, false, false }, 0, 0, uxt_t };
    uxt_t += 1 / 60.0;
    ui2d_begin(u, 600, 400, &in);
    ux_begin(x, u, (ui2d_rect){ 0, 0, 600, 400 }, uxt_t);
    ux_column_begin(x, (ui2d_rect){ 0, 0, 600, 400 });
    float y0 = ux_cursor(x);
    const char *link = ux_markdown(x, "md", md, 14);
    if (height) *height = ux_cursor(x) - y0;
    ux_column_end(x);
    ux_end(x);
    ui2d_end(u);
    return link;
}
int tests_ux_md(void) {
    tests_start("ux markdown (headings, lists, code, tables, links)");
    int passed = 0, failed = 0;
    ux *x = ux_new(NULL, NULL);
    ui2d_ctx *u = ui2d_new();
    ux_get_theme(x)->motion = 0;
    float h1 = 0, h2 = 0, h3 = 0;
    uxm_frame(x, u, "# Title\n\nA paragraph with **bold**, *em*, `code` and snake_case_words.", 590, 390, false, &h1);
    uxm_frame(x, u, "# Title\n\nA paragraph with **bold**, *em*, `code` and snake_case_words.\n\n- one\n- two\n  - nested\n1. first\n\n> quoted\n\n```\nint x;\n```\n\n---\n\n| a | b |\n|---|---|\n| 1 | `|` 2 |\n", 590, 390, false, &h2);
    CHECK(h1 > 30 && h2 > h1 + 100, "laid out: a heading and a paragraph %.0f, with lists, a quote, code, a rule and a table %.0f", h1, h2);
    char lng[4096] = "";
    for (int i = 0; i < 60; i++) strcat(lng, "word ");
    uxm_frame(x, u, lng, 590, 390, false, &h3);
    CHECK(h3 > 2 * 14, "a long paragraph wrapped (%.0f)", h3);
    const char *got = NULL;               // a link: clicked somewhere along the first line's start
    for (float mx = 2; mx < 80 && !got; mx += 3) {
        uxm_frame(x, u, "[Go](next.md) on", mx, 10, false, NULL);
        uxm_frame(x, u, "[Go](next.md) on", mx, 10, true, NULL);
        got = uxm_frame(x, u, "[Go](next.md) on", mx, 10, false, NULL);
    }
    CHECK(got && !strcmp(got, "next.md"), "a link clicked: its url (%s)", got ? got : "none");
    size_t n = 0;
    char *design = SDL_LoadFile("docs/DESIGN.md", &n);
    if (design) {
        float hd = 0;
        uxm_frame(x, u, design, 590, 390, false, &hd);
        CHECK(hd > 5000, "docs/DESIGN.md laid out whole (%.0f points)", hd);
        SDL_free(design);
    }
    ux_free(x);
    ui2d_free(u);
    (void)passed;
    return tests_end(!failed, NULL);
}

int tests_ui2d_graph(void) {
    tests_start("ui2d graph");
    int passed = 0, failed = 0;
    ui2d_ctx *u = ui2d_new();
    ui2d_graph *g = ui2d_graph_new();
    ui2d_graph_view v = { 0, 0, 1 };
    ui2d_input in = { 0 };
    in.mouse_in = true;
    // a big one: 250 x 200 nodes (50,000), a chain of 49,999 wires; 800 x 600 in view
    int N = 50000;
    tg_node *big = malloc(sizeof *big * N);
    for (int i = 0; i < N; i++) big[i] = (tg_node){ (i % 250) * 240.0f, (i / 250) * 120.0f };
    in.mouse_x = -10; in.mouse_y = -10;   // (out of the way)
    Uint64 t0 = SDL_GetTicksNS();
    tg_frame(g, u, in, &v, big, N, NULL, 0);
    double ms = (SDL_GetTicksNS() - t0) / 1e6;
    ui2d_graph_stats gs = ui2d_graph_get_stats(g);
    int nv = 0;
    ui2d_vertices(u, &nv);
    tests_note("  50,000 nodes, 49,999 wires: %d nodes and %d wires drawn, %d vertices, %.2f ms", gs.nodes_drawn, gs.links_drawn, nv, ms);
    CHECK(gs.nodes == N && gs.nodes_drawn > 0 && gs.nodes_drawn < 40 && gs.links_drawn < 80, "a big graph: only what's in view drawn (%d nodes, %d wires)", gs.nodes_drawn, gs.links_drawn);
    CHECK(nv < 60000, "a big graph: its vertices stay few (%d)", nv);
    // zoomed far out: boxes only, and the overview's cells don't grow with it
    v = (ui2d_graph_view){ 0, 0, 0.05f };
    tg_frame(g, u, in, &v, big, N, NULL, 0);
    gs = ui2d_graph_get_stats(g);
    ui2d_vertices(u, &nv);
    CHECK(gs.nodes_drawn > 1000 && nv < 1200000, "zoomed out: %d nodes as boxes, %d vertices", gs.nodes_drawn, nv);
    free(big);
    // two nodes: wiring by dragging from an output to an input
    tg_node two[3] = { { 0, 0 }, { 300, 0 }, { 0, 200 } };
    v = (ui2d_graph_view){ 50, 50, 1 };
    // node 1's output pin: x 160 (+50), y 24 + 3 + 30 + 10 = header + pad / 2 + row 1's middle
    float oy = 24 + 3 + 1.5f * 20, iy = 24 + 3 + 0.5f * 20;
    #define AT(x, y, d) do { in.mouse_x = (x) + 50; in.mouse_y = (y) + 50; in.down[0] = (d); tg_frame(g, u, in, &v, two, 3, none, 0); } while (0)
    static const int none[1] = { 0 };
    AT(160, oy, false); AT(160, oy, false);   // (hovered: the frame after)
    AT(160, oy, true); AT(250, 40, true); AT(300, iy, true); AT(300, iy, false);
    int from = 0, to = 0;
    CHECK(ui2d_graph_link_created(g, &from, &to) && from == 2 && to == 3, "a wire dragged from an output to an input: made (%d -> %d)", from, to);
    // an input already wired: pressed, its wire comes off
    int one[2] = { 2, 3 };
    #define AT1(x, y, d) do { in.mouse_x = (x) + 50; in.mouse_y = (y) + 50; in.down[0] = (d); tg_frame(g, u, in, &v, two, 3, one, 1); } while (0)
    AT1(300, iy, false); AT1(300, iy, false); AT1(300, iy, true);
    int rid = 0;
    CHECK(ui2d_graph_link_removed(g, &rid) && rid == 1, "an input wired, pressed: its wire comes off (%d)", rid);
    AT1(200, 300, true); AT1(200, 300, false);   // (let go nowhere: nothing made)
    CHECK(!ui2d_graph_link_created(g, &from, &to), "let go on nothing: no wire");
    // dragging a node by its title: it moves by the mouse's move over the zoom
    v.zoom = 2;
    #define AT2(x, y, d) do { in.mouse_x = (x) * 2 + 50; in.mouse_y = (y) * 2 + 50; in.down[0] = (d); tg_frame(g, u, in, &v, two, 3, none, 0); } while (0)
    AT2(80, 10, false); AT2(80, 10, false); AT2(80, 10, true);
    CHECK(ui2d_graph_is_selected(g, 1) && !ui2d_graph_is_selected(g, 2), "pressed: picked");
    for (int k = 1; k <= 5; k++) AT2(80 + k * 4, 10 + k * 2, true);
    AT2(100, 20, false); AT2(100, 20, false);
    CHECK(fabsf(two[0].x - 20) < 0.01f && fabsf(two[0].y - 10) < 0.01f && two[1].x == 300, "dragged: moved 20, 10 at zoom 2 (%.2f %.2f)", two[0].x, two[0].y);
    // a box on the background: the nodes it touches
    v.zoom = 1;
    AT(-30, 150, false); AT(-30, 150, false); AT(-30, 150, true); AT(200, 260, true); AT(200, 260, false);
    uint64_t picked[4];
    int np = ui2d_graph_selection(g, picked, 4);
    CHECK(np == 1 && picked[0] == 3, "a box: picks what it touches (%d: %llu)", np, np ? (unsigned long long)picked[0] : 0ull);
    ui2d_graph_set_add(g, true);
    AT(310, 10, false); AT(310, 10, false); AT(310, 10, true); AT(310, 10, false);
    ui2d_graph_set_add(g, false);
    np = ui2d_graph_selection(g, picked, 4);
    CHECK(np == 2, "Ctrl + click: added (%d picked)", np);
    ui2d_graph_delete_selected(g);
    AT(600, 500, false);
    uint64_t gone[4]; int ng = 0;
    while (ng < 4 && ui2d_graph_node_deleted(g, &gone[ng])) ng++;
    CHECK(ng == 2 && ((gone[0] == 3 && gone[1] == 2) || (gone[0] == 2 && gone[1] == 3)), "Delete: both, as events (%d)", ng);
    // the wheel zooms about the mouse: the point under it stays
    in.mouse_x = 400; in.mouse_y = 300; in.down[0] = false; in.wheel_y = 2;
    float cx = (400 - v.x) / v.zoom, cy = (300 - v.y) / v.zoom;
    tg_frame(g, u, in, &v, two, 3, none, 0);
    in.wheel_y = 0;
    CHECK(v.zoom > 1.3f && fabsf((400 - v.x) / v.zoom - cx) < 1e-3f && fabsf((300 - v.y) / v.zoom - cy) < 1e-3f, "the wheel: zoom %.3f about the mouse", v.zoom);
    // right: a drag pans, a click asks for the menu there
    float vx = v.x;
    in.mouse_x = 300; in.mouse_y = 550;   // (the background: below the nodes, left of the overview)
    tg_frame(g, u, in, &v, two, 3, none, 0); tg_frame(g, u, in, &v, two, 3, none, 0);
    in.down[1] = true; tg_frame(g, u, in, &v, two, 3, none, 0);
    in.mouse_x = 340; tg_frame(g, u, in, &v, two, 3, none, 0);
    in.down[1] = false; tg_frame(g, u, in, &v, two, 3, none, 0);
    CHECK(fabsf(v.x - vx - 40) < 1e-3f, "a right drag: pans (%.2f)", v.x - vx);
    ui2d_vec2 at = { 0 };
    in.down[1] = true; tg_frame(g, u, in, &v, two, 3, none, 0);
    in.down[1] = false; tg_frame(g, u, in, &v, two, 3, none, 0);
    CHECK(ui2d_graph_context(g, &at) && fabsf(at.x - (340 - v.x) / v.zoom) < 1e-3f, "a right click: the menu, there (%.1f %.1f)", at.x, at.y);
    // fit: every node in view
    ui2d_graph_fit(g, &v, 800, 600, 1);
    float lx = v.x + two[0].x * v.zoom, rx = v.x + (two[1].x + 160) * v.zoom;
    CHECK(lx >= 0 && rx <= 800 && v.zoom <= 1, "fit: every node in view (%.1f .. %.1f)", lx, rx);
    #undef AT
    #undef AT1
    #undef AT2
    ui2d_graph_free(g);
    ui2d_free(u);
    return tests_end(!failed, NULL);
}

#include "../engine/codegraph.h"

static int cg_find(const cg_graph *g, const char *title, int nth) {   // a node by its title (the nth such)
    for (int i = 0; i < g->nnodes; i++) if (!strcmp(g->nodes[i].title, title) && nth-- == 0) return i;
    return -1;
}
static bool cg_flows(const cg_graph *g, int from, int port, int to, bool back) {
    for (int e = 0; e < g->nedges; e++) if (g->edges[e].from == from && g->edges[e].port == port && g->edges[e].to == to && g->edges[e].back == back) return true;
    return false;
}
static bool cg_wired(const cg_graph *g, int from, int to, const char *name) {
    for (int l = 0; l < g->nlinks; l++)
        if (g->links[l].from == from && g->links[l].to == to && !strcmp(g->nodes[from].outs[g->links[l].out], name)) return true;
    return false;
}

int tests_codegraph(const char *pong) {
    tests_start("code graph");
    int passed = 0, failed = 0;
    const char *src =
        "#import \"replay\"\n"
        "static const int LIMIT = 3;\n"
        "typedef struct pt { double x, y; } pt;\n"
        "static double f(double a, int n) {\n"
        "    double sum = 0;\n"
        "    for (int i = 0; i < n; i++) {\n"
        "        double v = a * i;\n"
        "        if (v > 2) { sum += v; }\n"
        "        else if (v < 0) break;\n"
        "        else sum -= 1;\n"
        "    }\n"
        "    { int inner = 2; sum += inner; }\n"
        "    double half = sum / 2;\n"
        "    return half + sum;\n"
        "}\n"
        "void run(rp_world *w, rp_node *n, double dt) {\n"
        "    switch ((int)dt) { case 0: rp_log(\"zero\"); break; default: break; }\n"
        "    double k = f(dt, 3), unused;\n"
        "    rp_set_num(n, f\"x.{k}\".data(), k);\n"
        "}\n";
    cg_graph g;
    CHECK(cg_build(&g, src, -1, NULL) && !g.err[0], "a small file read (%s)", g.err);
    CHECK(g.functions == 2 && g.nframes == 3, "2 functions, 3 frames (the file's on top): %d, %d", g.functions, g.nframes);
    int head = cg_find(&g, "f", 0), loop = cg_find(&g, "for", 0), sum = cg_find(&g, "sum", 0), v = cg_find(&g, "v", 0);
    int iff = cg_find(&g, "if", 0), iff2 = cg_find(&g, "if", 1), plus = cg_find(&g, "sum +=", 0), brk = cg_find(&g, "break", 0);
    int half = cg_find(&g, "half", 0), ret = cg_find(&g, "return", 0), inner = cg_find(&g, "inner", 0), plus2 = cg_find(&g, "sum +=", 1);
    CHECK(head >= 0 && loop >= 0 && sum >= 0 && v >= 0 && iff >= 0 && iff2 >= 0 && plus >= 0 && brk >= 0 && half >= 0 && ret >= 0 && inner >= 0 && plus2 >= 0,
          "its statements found as nodes (%d statements)", g.statements);
    CHECK(g.nodes[head].kind == CG_FUNC && g.nodes[loop].kind == CG_LOOP && g.nodes[sum].kind == CG_DECL && g.nodes[brk].kind == CG_JUMP && g.nodes[ret].kind == CG_RETURN,
          "their kinds");
    // the flow: in order, into the loop's body, the if's branches, back round the loop, on after it
    CHECK(cg_flows(&g, head, CG_NEXT, sum, false) && cg_flows(&g, sum, CG_NEXT, loop, false) && cg_flows(&g, loop, CG_BODY, v, false), "the flow: the header, sum, the loop, its body");
    CHECK(cg_flows(&g, iff, CG_THEN, plus, false) && cg_flows(&g, iff, CG_ELSE, iff2, false) && cg_flows(&g, iff2, CG_THEN, brk, false), "an if's then and else (else if: an if)");
    CHECK(cg_flows(&g, plus, CG_NEXT, loop, true), "the loop's body wired back to it");
    CHECK(cg_flows(&g, loop, CG_NEXT, inner, false) && cg_flows(&g, inner, CG_NEXT, plus2, false), "after the loop: on (a block's statements in line)");
    int out_of_brk = 0;
    for (int e = 0; e < g.nedges; e++) if (g.edges[e].from == brk) out_of_brk++;
    CHECK(out_of_brk == 0, "break: the flow ends there (%d)", out_of_brk);
    // the variables: declared -> read; a parameter, a name read often: no wire; a block's names end with it
    CHECK(cg_wired(&g, v, iff, "v") && cg_wired(&g, v, plus, "v") && cg_wired(&g, half, ret, "half"), "wires: v into the if and sum +=, half into return");
    CHECK(!cg_wired(&g, sum, ret, "sum"), "sum, read 5 times: no wire (the code shows it)");
    bool param_wire = false;
    for (int l = 0; l < g.nlinks; l++) if (g.links[l].from == head) param_wire = true;
    CHECK(!param_wire, "parameters: no wires");
    CHECK(cg_wired(&g, inner, plus2, "inner"), "inner: wired in its block");
    int k = cg_find(&g, "k, unused", 0), set = cg_find(&g, "rp_set_num", 0), sw = cg_find(&g, "switch", 0);
    CHECK(k >= 0 && set >= 0 && cg_wired(&g, k, set, "k") && g.nodes[set].kind == CG_CALL, "a call (an f-string in it) reads k");
    CHECK(sw >= 0 && g.nodes[sw].kind == CG_SWITCH && cg_find(&g, "case", 0) >= 0 && cg_find(&g, "default", 0) >= 0, "a switch, its cases");
    CHECK(cg_find(&g, "LIMIT", 0) >= 0 && cg_find(&g, "typedef", 0) >= 0 && cg_find(&g, "#import", 0) >= 0, "the file's frame: #import, a global, a typedef");
    // the layout: then on the if's row to its right, else below; the loop's body under it; nothing on top of anything
    cg_node *I = &g.nodes[iff], *P = &g.nodes[plus], *E = &g.nodes[iff2], *L = &g.nodes[loop], *V = &g.nodes[v];
    CHECK(P->y == I->y && P->x > I->x + I->w && E->y > P->y && E->x == P->x, "an if's branches: then to its right, else below");
    CHECK(V->y > L->y + L->h && V->x > L->x, "a loop's body: under it");
    int overlaps = 0;
    for (int a = 0; a < g.nnodes; a++)
        for (int b = a + 1; b < g.nnodes; b++) {
            cg_node *A = &g.nodes[a], *B = &g.nodes[b];
            if (A->x < B->x + B->w && B->x < A->x + A->w && A->y < B->y + B->h && B->y < A->y + A->h) overlaps++;
        }
    CHECK(overlaps == 0, "no node on another (%d)", overlaps);
    float fb = g.frames[1].y + g.frames[1].h, f2 = g.frames[2].y;
    CHECK(f2 > fb, "the functions' frames, one under the other");
    cg_free(&g);
    // editing: the text changed where the statement is, and nowhere else
    const char *e0 =
        "void f(int n) {\n"
        "    int a = 1;   // one\n"
        "    for (int i = 0; i < n; i++) {\n"
        "        a += i;\n"
        "    }\n"
        "    { int x = 2; a += x; }\n"
        "    int b = a; int c = b;\n"
        "}\n";
    int el = (int)strlen(e0), ol = 0;
    CHECK(cg_build(&g, e0, el, NULL), "a function to edit");
    int ea = cg_find(&g, "a", 0), efor = cg_find(&g, "for", 0), ex = cg_find(&g, "x", 0), eb = cg_find(&g, "b", 0), ec = cg_find(&g, "c", 0);
    CHECK(g.nodes[ea].next == efor && g.nodes[efor].prev == ea && g.nodes[ex].prev == -1 && g.nodes[eb].prev == -1 && g.nodes[eb].next == ec,
          "siblings: in their block only (a block's statements aren't the ones around it)");
    CHECK(e0[g.nodes[efor].full_end - 1] == '}' && g.nodes[efor].end < g.nodes[efor].full_end, "a loop: its header, and the whole of it");
    char *o = cg_replace(e0, el, &g.nodes[efor], "while (a < 10)", &ol);
    CHECK(o && strstr(o, "    while (a < 10) {\n        a += i;\n    }\n") && ol == el - (g.nodes[efor].end - g.nodes[efor].pos) + 14, "replace: a loop's header");
    free(o);
    o = cg_delete(e0, el, &g.nodes[efor], &ol);
    CHECK(o && !strcmp(o, "void f(int n) {\n    int a = 1;   // one\n    { int x = 2; a += x; }\n    int b = a; int c = b;\n}\n"), "delete: a loop, its body and its lines");
    free(o);
    o = cg_delete(e0, el, &g.nodes[eb], &ol);
    CHECK(o && strstr(o, "\n    int c = b;\n}"), "delete: a statement sharing its line (the line kept)");
    free(o);
    o = cg_swap(e0, el, &g.nodes[ea], &g.nodes[efor], &ol);
    CHECK(o && strstr(o, "{\n    for (int i = 0; i < n; i++) {\n        a += i;\n    }\n    int a = 1;   // one\n    {") && ol == el, "swap: two statements' lines (a comment goes with its line)");
    free(o);
    o = cg_swap(e0, el, &g.nodes[eb], &g.nodes[ec], &ol);
    CHECK(o && strstr(o, "    int c = b; int b = a;\n"), "swap: two on one line");
    free(o);
    o = cg_insert_after(e0, el, &g.nodes[efor], "rp_log(\"after\")", &ol);
    CHECK(o && strstr(o, "    }\n    rp_log(\"after\");\n    { int x"), "add after: its own line, the indent, a ';'");
    free(o);

    {   // the scope map (cgscope.h, Replay's resolve.lua): names to declarations; an edit keeps them or is refused
        cg_scope sc;
        CHECK(cg_scope_build(&sc, e0, el), "the scope map of a function");
        int da = -1, dx = -1, di = -1;
        for (int i = 0; i < sc.ndecls; i++) { if (!strcmp(sc.decls[i].name, "a")) da = i; if (!strcmp(sc.decls[i].name, "x")) dx = i; if (!strcmp(sc.decls[i].name, "i")) di = i; }
        int au[8];
        CHECK(da >= 0 && sc.decls[da].kind == CGD_LOCAL && cg_scope_uses(&sc, da, au, 8) == 3 && dx >= 0 && sc.decls[dx].depth == 2 && di >= 0 && sc.decls[di].scope_end < sc.decls[dx].pos,
              "a: a local, read 3 times; x: in its block; the for's i: ends with its body");
        struct { const char *what; char *text; int len; bool keeps; } edits[4];
        int n = 0, l;
        edits[n].what = "delete the loop"; edits[n].text = cg_delete(e0, el, &g.nodes[efor], &l); edits[n].len = l; edits[n++].keeps = true;
        edits[n].what = "delete b (c reads it)"; edits[n].text = cg_delete(e0, el, &g.nodes[eb], &l); edits[n].len = l; edits[n++].keeps = false;
        edits[n].what = "the loop before a (it reads a)"; edits[n].text = cg_swap(e0, el, &g.nodes[ea], &g.nodes[efor], &l); edits[n].len = l; edits[n++].keeps = false;
        edits[n].what = "the loop after b (what it reads still before it)"; edits[n].text = cg_move_after(e0, el, &g.nodes[efor], &g.nodes[eb], &l); edits[n].len = l; edits[n++].keeps = true;
        for (int i = 0; i < n; i++) {
            cg_scope ns;
            cg_posmap pm;
            int bad = -1;
            bool same = edits[i].text && cg_scope_build(&ns, edits[i].text, edits[i].len) && cg_posmap_texts(&pm, e0, el, edits[i].text, edits[i].len) &&
                        cg_same_bindings(&sc, &ns, &pm, NULL, 0, &bad);
            CHECK(edits[i].text && same == edits[i].keeps, "%s: names %s (%s)", edits[i].what, same ? "kept" : "would change", bad >= 0 ? e0 + bad : "");
            if (edits[i].text) { cg_scope_free(&ns); cg_posmap_free(&pm); }
            free(edits[i].text);
        }
        cg_scope_free(&sc);
        // every game's systems: each local and parameter read after it's declared, inside its scope
        int files = 0, bad = 0, uses = 0;
        char gdir[1024];
        sibling(pong, "", gdir, sizeof gdir);
        char **gs = SDL_GlobDirectory(gdir, "*/systems/*/system.c2", 0, &files);
        for (int f = 0; gs && f < files; f++) {
            char path[1400];
            SDL_snprintf(path, sizeof path, "%s/%s", gdir, gs[f]);
            size_t fl = 0;
            char *txt = SDL_LoadFile(path, &fl);
            cg_scope fs;
            if (!txt || !cg_scope_build(&fs, txt, (int)fl)) { SDL_free(txt); bad++; continue; }
            for (int u = 0; u < fs.nuses; u++) {
                int d = fs.uses[u].decl;
                uses++;
                if (d >= 0 && (fs.decls[d].kind == CGD_LOCAL || fs.decls[d].kind == CGD_PARAM) && (fs.uses[u].pos < fs.decls[d].pos || fs.uses[u].pos > fs.decls[d].scope_end)) {
                    if (bad < 3) tests_note("  %s: %.*s at %d outside its scope", gs[f], fs.uses[u].end - fs.uses[u].pos, txt + fs.uses[u].pos, fs.uses[u].pos);
                    bad++;
                }
            }
            cg_scope_free(&fs);
            SDL_free(txt);
        }
        CHECK(files > 20 && !bad, "every game's systems (%d files, %d names used): each local read inside its scope (%d not)", files, uses, bad);
        SDL_free(gs);
    }
    int ein = cg_find(&g, "a +=", 0), ehead = cg_find(&g, "f", 0);
    o = cg_move_after(e0, el, &g.nodes[ea], &g.nodes[efor], &ol);
    CHECK(o && strstr(o, "{\n    for (int i = 0; i < n; i++) {\n        a += i;\n    }\n    int a = 1;   // one\n    {") && ol == el, "move after: a statement after a loop (a wire dropped)");
    free(o);
    o = cg_move_after(e0, el, &g.nodes[ea], &g.nodes[ein], &ol);
    CHECK(o && strstr(o, "{\n    for (int i = 0; i < n; i++) {\n        a += i;\n        int a = 1;   // one\n    }\n"), "move after: into a loop's body, re-indented");
    free(o);
    o = cg_move_after(e0, el, &g.nodes[efor], &g.nodes[ein], &ol);
    CHECK(!o, "move after: not into itself");
    free(o);
    o = cg_move_after(e0, el, &g.nodes[ec], &g.nodes[ea], &ol);
    CHECK(!o, "move after: not one sharing its line");
    free(o);
    o = cg_insert_first(e0, el, &g.nodes[ehead], "double t = 0", &ol);
    CHECK(o && !strncmp(o, "void f(int n) {\n    double t = 0;\n    int a = 1;", 44), "add first: a function's first statement");
    free(o);
    cg_free(&g);
    // annotations: //@node, //@frame, //@comment, //@tie read and applied; edits carry a statement's tag with it
    const char *a0 =
        "void f(int n) {\n"
        "    //@frame dx=0 dy=100\n"
        "    //@comment dx=-10 dy=-30 w=400 h=90 title=The setup part\n"
        "    //@tie id=t1 dx=300 dy=60\n"
        "    int a = 1;\n"
        "    //@node dx=40 dy=-12 color=#e06c75 alpha=0.6 via=a:t1\n"
        "    int b = a;\n"
        "}\n";
    const char *p0 = "void f(int n) {\n    int a = 1;\n    int b = a;\n}\n";
    cg_graph pg;
    CHECK(cg_build(&g, a0, -1, NULL) && cg_build(&pg, p0, -1, NULL), "an annotated function read");
    int ab = cg_find(&g, "b", 0), pb = cg_find(&pg, "b", 0), aa = cg_find(&g, "a", 0);
    CHECK(fabsf(g.nodes[ab].x - (pg.nodes[pb].x + 40)) < 0.01f && fabsf(g.nodes[ab].y - (pg.nodes[pb].y + 100 - 12)) < 0.01f,
          "//@node and //@frame: offsets from the layout (%.0f,%.0f)", g.nodes[ab].x, g.nodes[ab].y);
    CHECK(g.nodes[ab].color == 0xe06c75 + 1 && fabsf(g.nodes[ab].alpha - 0.6f) < 1e-6f && !strcmp(g.nodes[ab].via, "a:t1") && g.nodes[aa].tag_pos < 0,
          "//@node: colour, alpha, via; a statement without one");
    CHECK(g.ncomments == 1 && !strcmp(g.comments[0].title, "The setup part") && g.comments[0].w == 400 && g.nties == 1 && !strcmp(g.ties[0].id, "t1"),
          "//@comment, //@tie");
    float head_x = g.nodes[g.frames[1].head].x, head_y = g.nodes[g.frames[1].head].y;
    CHECK(g.comments[0].x == head_x - 10 && g.comments[0].y == head_y - 30 && g.ties[0].x == head_x + 300 && g.ties[0].y == head_y + 60,
          "comments and ties: placed from the function's header");
    g.nodes[ab].x += 500;                 // (dragged far: its frame holds it)
    cg_frame_fit(&g, 1, 16);
    CHECK(g.frames[1].x + g.frames[1].w >= g.nodes[ab].x + g.nodes[ab].w + 16 - 0.01f && g.frames[1].y <= g.comments[0].y - 16,
          "a frame grows to hold its nodes and comments, wherever they are");
    int al = (int)strlen(a0);
    o = cg_delete(a0, al, &g.nodes[ab], &ol);
    CHECK(o && !strstr(o, "//@node") && !strstr(o, "int b"), "delete: its //@node line goes with it");
    free(o);
    o = cg_swap(a0, al, &g.nodes[aa], &g.nodes[ab], &ol);
    CHECK(o && strstr(o, "    //@node dx=40 dy=-12 color=#e06c75 alpha=0.6 via=a:t1\n    int b = a;\n    int a = 1;\n"), "swap: tags move with their statements");
    free(o);
    o = cg_tag_line(a0, al, g.nodes[ab].tag_pos, g.nodes[ab].tag_end, 0, "//@node dx=50 dy=0", &ol);
    CHECK(o && strstr(o, "    //@node dx=50 dy=0\n    int b = a;"), "a tag line changed");
    free(o);
    o = cg_tag_line(a0, al, -1, -1, g.nodes[aa].pos, "//@node dx=5 dy=5", &ol);
    CHECK(o && strstr(o, "    //@node dx=5 dy=5\n    int a = 1;"), "a tag line added, its statement's indent");
    free(o);
    o = cg_tag_line(a0, al, g.frames[1].tag_pos, g.frames[1].tag_end, 0, "", &ol);
    CHECK(o && !strstr(o, "@frame") && strstr(o, "{\n    //@comment"), "a tag line taken off");
    free(o);
    char tv[64];
    cg_tag_get("//@comment dx=1 w=300 title=A long title", "title", tv, sizeof tv);
    CHECK(!strcmp(tv, "A long title"), "a title: to the line's end");
    cg_free(&g); cg_free(&pg);
    // expression nodes: a call's arguments that are more than a name, a member or a literal; //@expr moves one
    const char *x0 =
        "void f(rp_node *n, double dt) {\n"
        "    double sp = 2;\n"
        "    //@expr slot=3 dx=-30 dy=12\n"
        "    //@node dx=10 dy=0\n"
        "    rp_set_num(n, \"x\", sp * dt + 1);\n"
        "    double k = clamp(sp, lo(sp), n->max);\n"
        "    return;\n"
        "}\n";
    const char *x1 = "void f(rp_node *n, double dt) {\n    double sp = 2;\n    rp_set_num(n, \"x\", sp * dt + 1);\n    double k = clamp(sp, lo(sp), n->max);\n    return;\n}\n";
    CHECK(cg_build(&g, x0, -1, NULL) && cg_build(&pg, x1, -1, NULL), "calls with expressions read");
    int xs = cg_find(&g, "rp_set_num", 0), xe = cg_find(&g, "expression", 0), xsp = cg_find(&g, "sp", 0), xk = cg_find(&g, "k", 0), xlo = cg_find(&g, "lo", 0);
    int ps = cg_find(&pg, "rp_set_num", 0), pe = cg_find(&pg, "expression", 0);
    CHECK(xs >= 0 && xe >= 0 && xlo >= 0 && g.nodes[xe].kind == CG_EXPR && g.nodes[xe].parent == xs && g.nodes[xe].slot == 3 &&
          g.nodes[xlo].parent == xk && g.nodes[xlo].slot == 2 && cg_find(&g, "expression", 1) < 0, "an expression node for each argument worth one (sp * dt + 1, lo(sp); not n, \"x\", sp, n->max)");
    CHECK(g.statements == 4, "expressions aren't statements (%d)", g.statements);
    CHECK(cg_wired(&g, xsp, xe, "sp") && !cg_wired(&g, xsp, xs, "sp") && cg_wired(&g, xe, xs, "value") && !strcmp(g.nodes[xs].ins[g.nodes[xs].nins - 1], "arg 3"),
          "its variables wired into it, its value into the statement's input for that argument");
    CHECK(cg_wired(&g, xsp, xk, "sp") && cg_wired(&g, xsp, xlo, "sp"), "a variable read by both: wired to both");
    cg_metrics cm;
    cg_metrics_default(&cm);
    CHECK(pg.nodes[pe].y >= pg.nodes[ps].y + pg.nodes[ps].h && fabsf(pg.nodes[pe].x + pg.nodes[pe].w - (pg.nodes[ps].x - cm.gap_x / 3)) < 0.01f && !g.nodes[xe].flow_in && !g.nodes[xe].flow_out,
          "under its statement, left of it (its value flows right, into it), out of the flow");
    CHECK(fabsf(g.nodes[xe].x - (pg.nodes[pe].x - 30)) < 0.01f && fabsf(g.nodes[xe].y - (pg.nodes[pe].y + 12)) < 0.01f && fabsf(g.nodes[xs].x - (pg.nodes[ps].x + 10)) < 0.01f,
          "//@expr slot=3 moves it, //@node its statement (both above it, in any order)");
    o = cg_delete(x0, (int)strlen(x0), &g.nodes[xs], &ol);
    CHECK(o && !strstr(o, "//@expr") && !strstr(o, "//@node") && !strstr(o, "rp_set_num"), "delete: its //@expr lines go with it");
    free(o);
    cg_free(&g); cg_free(&pg);
    // type annotations: ///@param, ///@return right above a function
    const char *ta =
        "/// the speed after a hit\n"
        "///@param base how fast it was\n"
        "///@param boost\n"
        "///@return speed\n"
        "static double hit(double base, const float *boost) {\n"
        "    return base * 2;\n"
        "}\n"
        "void tick(rp_node *n) {\n"
        "    rp_set_num(n, \"v\", hit(1, NULL));\n"
        "}\n";
    CHECK(cg_build(&g, ta, -1, NULL), "an annotated function read");
    int th = cg_find(&g, "hit", 0), tr = cg_find(&g, "return", 0), tx = cg_find(&g, "hit", 1);
    CHECK(th >= 0 && g.nodes[th].kind == CG_FUNC && g.nodes[th].nouts == 2 && !strcmp(g.nodes[th].outs[0], "base: double") && !strcmp(g.nodes[th].outs[1], "boost: const float *"),
          "///@param: the header's outputs, typed from the signature (%s | %s)", th >= 0 ? g.nodes[th].outs[0] : "", th >= 0 ? g.nodes[th].outs[1] : "");
    CHECK(tr >= 0 && g.nodes[tr].nins >= 1 && !strcmp(g.nodes[tr].ins[g.nodes[tr].nins - 1], "speed"), "///@return: its returns' input named");
    CHECK(tx >= 0 && g.nodes[tx].kind == CG_EXPR && !strcmp(g.nodes[tx].outs[0], "speed"), "///@return: a call's expression node, its value named");
    cg_free(&g);
    // every system, plugin and engine source here: read, laid out, nothing left unplaced or on top of another
    char dir[1200];
    sibling(pong, "", dir, sizeof dir);
    const char *roots[] = { "games", "plugins", "editor/engine" };
    int files = 0, bad = 0, nodes = 0;
    Uint64 t0 = SDL_GetTicksNS();
    for (int r = 0; r < 3; r++) {
        char root[1400];
        SDL_snprintf(root, sizeof root, "%s/../%s", dir, roots[r]);
        int n = 0;
        char **list = SDL_GlobDirectory(root, r == 0 ? "*/systems/*/system.c2" : r == 1 ? "*/plugin.c2" : "*.c", 0, &n);
        for (int i = 0; list && i < n; i++) {
            if (strstr(list[i], "3rd")) continue;   // (others' code: the engine's own is enough)
            char f[1600];
            SDL_snprintf(f, sizeof f, "%s/%s", root, list[i]);
            size_t len = 0;
            char *text = SDL_LoadFile(f, &len);
            if (!text) continue;
            files++;
            cg_graph h;
            if (!cg_build(&h, text, (int)len, NULL)) bad++;
            else {
                nodes += h.nnodes;
                for (int a = 1; a < h.nnodes; a++) if (h.nodes[a].x == 0 && h.nodes[a].y == 0) { bad++; if (bad < 4) tests_note("  %s: node %d unplaced", list[i], a); break; }
            }
            cg_free(&h);
            SDL_free(text);
        }
        SDL_free(list);
    }
    double ms = (SDL_GetTicksNS() - t0) / 1e6;
    tests_note("  %d files, %d nodes, %.1f ms", files, nodes, ms);
    CHECK(files > 30 && !bad, "every source here read and laid out (%d files, %d bad)", files, bad);
    return tests_end(!failed, NULL);
}

#include "../engine/ui2d_rd.h"
void tests_ui2d_scene(rd_backend *b, rd_target t, assets *pics) {
    ui2d_ctx *u = ui2d_new();
    ui2d_font f;
    bool has_font = ui2d_rd_default_font(pics, 16, &f);
    asset_pic pic;
    bool has_pic = assets_get(pics, "/test.png", NULL, &pic);
    ui2d_begin(u, 256, 256, NULL);
    ui2d_rect_fill_v(u, (ui2d_rect){ 0, 0, 256, 256 }, (ui2d_color){ 24, 26, 34, 255 }, (ui2d_color){ 44, 30, 60, 255 });
    ui2d_rect_fill(u, (ui2d_rect){ 12, 12, 110, 70 }, 10, (ui2d_color){ 60, 120, 200, 255 });
    ui2d_rect_stroke(u, (ui2d_rect){ 12, 12, 110, 70 }, 10, 3, (ui2d_color){ 240, 240, 255, 255 });
    ui2d_circle_fill(u, (ui2d_vec2){ 180, 46 }, 30, (ui2d_color){ 240, 170, 60, 220 });
    ui2d_circle_stroke(u, (ui2d_vec2){ 180, 46 }, 30, 2, (ui2d_color){ 255, 255, 255, 255 });
    ui2d_triangle_fill(u, (ui2d_vec2){ 230, 20 }, (ui2d_vec2){ 250, 70 }, (ui2d_vec2){ 210, 70 }, (ui2d_color){ 90, 220, 120, 255 });
    ui2d_bezier(u, (ui2d_vec2){ 16, 110 }, (ui2d_vec2){ 120, 90 }, (ui2d_vec2){ 130, 170 }, (ui2d_vec2){ 240, 120 }, 4, (ui2d_color){ 255, 90, 140, 255 });
    ui2d_line(u, (ui2d_vec2){ 16, 100 }, (ui2d_vec2){ 240, 100 }, 1, (ui2d_color){ 255, 255, 255, 120 });
    if (has_font) ui2d_text(u, &f, (ui2d_vec2){ 16, 132 }, 16, (ui2d_color){ 255, 255, 255, 255 }, "Replay\xc2\xb2 ui2d: \xc3\xa1 \xc3\xb1 ok", -1);
    if (has_pic) ui2d_image(u, pic.image.id, (ui2d_rect){ 16, 160, 40, 40 }, (ui2d_rect){ 0, 0, 1, 1 }, (ui2d_color){ 255, 255, 255, 255 });
    // a window: its contents (a long text, a circle) cut at its edge
    ui2d_rect_fill(u, (ui2d_rect){ 70, 160, 80, 50 }, 4, (ui2d_color){ 20, 20, 24, 255 });
    if (ui2d_push_clip(u, (ui2d_rect){ 74, 164, 72, 42 })) {
        ui2d_circle_fill(u, (ui2d_vec2){ 140, 200 }, 22, (ui2d_color){ 120, 90, 230, 255 });
        if (has_font) ui2d_text(u, &f, (ui2d_vec2){ 74, 166 }, 13, (ui2d_color){ 230, 230, 230, 255 }, "a long line cut off\nand another", -1);
    }
    ui2d_pop_clip(u);
    // a canvas at 40%: four nodes and their wires
    ui2d_push_clip(u, (ui2d_rect){ 160, 150, 90, 100 });
    ui2d_push_transform(u, 160, 150, 0.4f);
    for (int i = 0; i < 4; i++) {
        ui2d_rect r = { 10.0f + (i % 2) * 110, 10.0f + (i / 2) * 120, 90, 70 };
        ui2d_rect_fill(u, r, 8, (ui2d_color){ 52, 56, 66, 255 });
        ui2d_rect_fill(u, (ui2d_rect){ r.x, r.y, r.w, 18 }, 8, (ui2d_color){ 70, 110, 180, 255 });
        if (i % 2 == 0) ui2d_bezier(u, (ui2d_vec2){ r.x + 90, r.y + 40 }, (ui2d_vec2){ r.x + 105, r.y + 40 }, (ui2d_vec2){ r.x + 105, r.y + 40 }, (ui2d_vec2){ r.x + 110, r.y + 40 }, 3, (ui2d_color){ 230, 200, 80, 255 });
    }
    ui2d_pop_transform(u);
    ui2d_pop_clip(u);
    ui2d_end(u);
    ui2d_rd_draw(b, t, u, 256, 256, (const float[4]){ 0, 0, 0, 1 });
    ui2d_free(u);
}

// (this file's macros end with it: Replay2 builds as one translation unit, replay.c)
#undef CHECK
#undef SUITE_END
