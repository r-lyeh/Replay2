// mcp.c: see mcp.h
#include "mcp.h"
#include "engine/net.h"
#include "build.h"
#include "engine/image.h"
#include "engine/stage.h"
#include "engine/review.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(_WIN32)
#include <sys/stat.h>
#endif

// ---- text made as it grows; JSON ----

typedef struct mtext { char *s; size_t n, cap; } mtext;
static void mt_put(mtext *t, const char *s, size_t n) {
    if (t->n + n + 1 > t->cap) { while (t->n + n + 1 > t->cap) t->cap = t->cap ? t->cap * 2 : 256; t->s = realloc(t->s, t->cap); }
    memcpy(t->s + t->n, s, n);
    t->n += n;
    t->s[t->n] = 0;
}
static void mt_str(mtext *t, const char *s) { mt_put(t, s, strlen(s)); }
static void mt_fmt(mtext *t, SDL_PRINTF_FORMAT_STRING const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    char *s = NULL;
    int n = SDL_vasprintf(&s, fmt, a);
    va_end(a);
    if (n > 0) mt_put(t, s, (size_t)n);
    SDL_free(s);
}
static int utf8_len(const unsigned char *s) {   // a whole character's bytes, 0: not one
    int n = s[0] < 0x80 ? 1 : s[0] >= 0xc2 && s[0] < 0xe0 ? 2 : s[0] >= 0xe0 && s[0] < 0xf0 ? 3 : s[0] >= 0xf0 && s[0] < 0xf5 ? 4 : 0;
    for (int i = 1; i < n; i++) if ((s[i] & 0xc0) != 0x80) return 0;
    return n;
}
static void json_str(mtext *t, const char *s) {
    mt_put(t, "\"", 1);
    for (const unsigned char *p = (const unsigned char *)s; *p; ) {
        if (*p == '"' || *p == '\\') { char e[2] = { '\\', (char)*p++ }; mt_put(t, e, 2); }
        else if (*p == '\n') { mt_put(t, "\\n", 2); p++; }
        else if (*p < 0x20 || *p == 0x7f) mt_fmt(t, "\\u%04x", *p++);
        else {
            int n = utf8_len(p);
            mt_put(t, n ? (const char *)p : "?", n ? (size_t)n : 1);
            p += n ? n : 1;
        }
    }
    mt_put(t, "\"", 1);
}
static void json_put(mtext *t, const value *v) {
    switch (v->kind) {
    case V_NULL: mt_str(t, "null"); break;
    case V_BOOL: mt_str(t, v->b ? "true" : "false"); break;
    case V_NUM:
        if (!(v->n - v->n == 0)) mt_str(t, "null");   // (not a number, infinite: JSON has none)
        else if (v->n == SDL_floor(v->n) && SDL_fabs(v->n) < 1e15) mt_fmt(t, "%.0f", v->n);
        else mt_fmt(t, "%.17g", v->n);
        break;
    case V_STR: json_str(t, v->s ? v->s : ""); break;
    case V_LIST: mt_str(t, "["); for (int i = 0; i < v->count; i++) { if (i) mt_str(t, ","); json_put(t, &v->items[i]); } mt_str(t, "]"); break;
    case V_OBJ: mt_str(t, "{"); for (int i = 0; i < v->count; i++) { if (i) mt_str(t, ","); json_str(t, v->keys[i]); mt_str(t, ":"); json_put(t, &v->items[i]); } mt_str(t, "}"); break;
    }
}
char *json_write(const value *v) { mtext t = { 0 }; json_put(&t, v); return t.s; }
static char *base64(const unsigned char *p, size_t n) {
    static const char d[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char *o = malloc((n + 2) / 3 * 4 + 1), *q = o;
    for (size_t i = 0; i < n; i += 3) {
        unsigned v = (unsigned)p[i] << 16 | (i + 1 < n ? (unsigned)p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        *q++ = d[v >> 18]; *q++ = d[v >> 12 & 63]; *q++ = i + 1 < n ? d[v >> 6 & 63] : '='; *q++ = i + 2 < n ? d[v & 63] : '=';
    }
    *q = 0;
    return o;
}

// ---- the log's last lines ----

enum { MLOG = 512 };
static struct { int level; long long n; char *text; } mlog[MLOG];
static long long mlog_n;
void mcp_heard(int level, const char *text) {   // (the main thread's: editor_log)
    int i = (int)(mlog_n % MLOG);
    SDL_free(mlog[i].text);
    mlog[i].level = level; mlog[i].text = SDL_strdup(text); mlog[i].n = ++mlog_n;
}

static bool mcp_hidden, mcp_quits;        // (this editor has no window: an assistant's own, at a file of its own, beside the user's)
static Uint64 mcp_heard_at;

// ---- the tools ----

static const char TOOLS[] =
"[{name:'state',description:'What the editor is doing: the world open, playing or not, the tick, the selection, systems that do not compile or crashed (their messages), where a breakpoint stopped, the network session, frame times. Call it first.',inputSchema:{type:'object',properties:{}}},"
"{name:'open',description:'Open a world (a game folder, as games/Pong). It loads beside the open one: call state after a moment. If no editor is running, one is started. headless true: in an editor of your own with no window (started if there is none; the user is not disturbed, it draws all the same: screenshot works); false: in the one on the screen. The other tools go to the one last opened in.',inputSchema:{type:'object',properties:{world:{type:'string',description:'The folder'},headless:{type:'boolean',description:'Default: the one in use'}},required:['world']}},"
"{name:'tree',description:'The nodes of the world: their paths and the names of their components.',inputSchema:{type:'object',properties:{path:{type:'string',description:'From this node (default /)'},depth:{type:'integer',description:'Levels below it (default 4)'}}}},"
"{name:'get',description:'A node: its components and their values (JSON5), its children.',inputSchema:{type:'object',properties:{path:{type:'string'}},required:['path']}},"
"{name:'set',description:'Write a component of a node, whole (node and component are made if missing). Not playing: an undo step, not saved to disk until save. Playing: Stop takes it back.',inputSchema:{type:'object',properties:{path:{type:'string'},component:{type:'string'},value:{description:'Its value: any JSON'}},required:['path','component','value']}},"
"{name:'unset',description:'Take a component off a node, or (no component) remove the node and all below it. Undoable.',inputSchema:{type:'object',properties:{path:{type:'string'},component:{type:'string'}},required:['path']}},"
"{name:'edit',description:'Undo, redo, or save the changed components to the world folder. Not while playing.',inputSchema:{type:'object',properties:{action:{type:'string',enum:['undo','redo','save']}},required:['action']}},"
"{name:'play',description:'play (a new session from stopped, or on), pause, stop (the world as it was before play), continue (on from a breakpoint), or step: pause and run ticks (1/60 s each) at once, telling the hash of the world after.',inputSchema:{type:'object',properties:{action:{type:'string',enum:['play','pause','stop','step','continue']},ticks:{type:'integer',description:'step: how many (default 1, at most 36000)'}},required:['action']}},"
"{name:'seek',description:'Go to a tick of the session (0 to the last): the world as it was then. Pauses.',inputSchema:{type:'object',properties:{tick:{type:'integer'}},required:['tick']}},"
"{name:'key',description:'A key to the game, in a session: pressed for some ticks (run at once, paused), or down or up and left so. Names as the systems see them: w, space, left, return, pad a.',inputSchema:{type:'object',properties:{key:{type:'string'},ticks:{type:'integer',description:'Held this many ticks, then let go'},down:{type:'boolean',description:'Without ticks: pressed (true) or let go (false)'},when:{type:'string',description:'A C2 expression looked at each frame while it plays: the key is held while it is true. To play a game against its user, as a paddle that follows the ball. An empty one: no more.'},player:{type:'integer',description:'Default 1'}},required:['key']}},"
"{name:'screenshot',description:'What is on the screen now: the whole editor window, or the game view alone.',inputSchema:{type:'object',properties:{what:{type:'string',enum:['window','game']}}}},"
"{name:'log',description:'The last lines of the Log: compile errors, crashes, what systems say, slow frames.',inputSchema:{type:'object',properties:{lines:{type:'integer',description:'Default 40'},after:{type:'integer',description:'Only lines numbered above this'},contains:{type:'string'}}}},"
"{name:'console',description:'A line of C2 run in the world, as in the Console panel (stopped at a breakpoint: with the variables there, read or changed): an expression is shown (rp_num(rp_node_at(w, \"/objects/ball\"), \"transform.x\")), statements are run.',inputSchema:{type:'object',properties:{line:{type:'string'}},required:['line']}},"
"{name:'video',description:'The session so far (up to the tick shown) as an .mp4, its sound too: made by another process from the log of the keys, the editor goes on. No file: how the last one is going.',inputSchema:{type:'object',properties:{file:{type:'string',description:'Where, whole: C:/videos/run.mp4'},from:{type:'number',description:'Seconds (default 0)'},to:{type:'number',description:'Seconds (default: now)'},width:{type:'integer',description:'Default: the shape of the game, 720 lines'},height:{type:'integer'}}}},"
"{name:'online',description:'Playing with others: host (others join; tells where), join (an address as 192.168.1.20:21345, or none: whoever hosts this game on this network), watch (the same, to look on without playing), kick a player (the host), leave, or status (who is in, their round trip). Two editors on one computer can play each other.',inputSchema:{type:'object',properties:{action:{type:'string',enum:['host','join','watch','kick','leave','status']},address:{type:'string'},player:{type:'integer'}},required:['action']}},"
"{name:'build',description:'Build Replay2 itself again from its sources, after changing them (a minute or two: call it again until it says how it went). The editors that run go on as they were: quit and open to use the new one.',inputSchema:{type:'object',properties:{fast:{type:'boolean',description:'Optimized: slower to build, faster to run (Windows; elsewhere always)'}}}},"
"{name:'quit',description:'Close the headless editor (never the one on the screen: that one is the user\\'s).',inputSchema:{type:'object',properties:{}}},"
"{name:'breakpoint',description:'Set or take off a breakpoint in a system. Stopped there, state says so with the variables; play continue goes on.',inputSchema:{type:'object',properties:{file:{type:'string',description:'systems/ball/system.c2'},line:{type:'integer'},on:{type:'boolean',description:'Default true'}},required:['file','line']}}]";

static const char *arg_s(const value *a, const char *k, const char *none) { const value *v = a ? value_get(a, k) : NULL; return v && v->kind == V_STR ? v->s : none; }
static double arg_n(const value *a, const char *k, double none) { const value *v = a ? value_get(a, k) : NULL; return v && v->kind == V_NUM ? v->n : none; }
static value answer(const char *text, bool wrong) {   // { content: [{ type: "text", text }], isError }
    value r = value_obj(), list = value_list(), c = value_obj();
    value_set(&c, "type", value_str("text"));
    value_set(&c, "text", value_str(text && *text ? text : "(nothing)"));
    value_push(&list, c);
    value_set(&r, "content", list);
    if (wrong) value_set(&r, "isError", value_bool(true));
    return r;
}
static value answer_text(mtext *t) { value r = answer(t->s, false); free(t->s); return r; }

static const char *world_there(const char *dir, char *buf, size_t cap) {   // as given, or beside the executable (games/Pong)
    SDL_PathInfo info;
    const char *base = SDL_GetBasePath();
    if (SDL_GetPathInfo(dir, &info) || !base) return dir;
    SDL_snprintf(buf, cap, "%s%s", base, dir);
    return SDL_GetPathInfo(buf, &info) ? buf : NULL;
}
static void tree_of(world *w, node_h h, int depth, mtext *t, int *left) {
    char path[1024];
    if ((*left)-- <= 0) { if (*left == -1) mt_str(t, "... (more: ask for a path below)\n"); return; }
    world_path(w, h, path, sizeof path);
    mt_str(t, path);
    int n = world_ncomps(w, h);
    for (int i = 0; i < n; i++) mt_fmt(t, "%s%s", i ? ", " : "  [", world_kind_name(w, world_comp(w, h, i)));
    if (n) mt_str(t, "]");
    int kids = 0;
    for (node_h c = world_first(w, h); c.idx; c = world_next(w, c)) kids++;
    if (kids && depth <= 0) mt_fmt(t, "  (%d below)", kids);
    mt_str(t, "\n");
    if (depth > 0) for (node_h c = world_first(w, h); c.idx && *left >= 0; c = world_next(w, c)) tree_of(w, c, depth - 1, t, left);
}
static void where_now(const mcp_host *h, mtext *t) {   // the session, in a line
    timeline *tl = *h->t;
    play_state p = editor_play_state(h->ed);
    mt_fmt(t, "%s", p == PLAY_STOPPED ? "stopped" : p == PLAY_PAUSED ? "paused" : "playing");
    if (p != PLAY_STOPPED && tl) {
        char hash[17];
        tl_hash_text(world_hash(*h->w), hash);
        mt_fmt(t, " at tick %lld of %lld (%.2f s), hash %s", (long long)tl_now(tl), (long long)tl_last(tl), (double)tl_now(tl) * TL_DT, hash);
    }
    mt_str(t, "\n");
}
static void systems_wrong(const mcp_host *h, mtext *t) {
    for (int i = 0; *h->c && i < code_count(*h->c); i++) {
        const code_system *s = code_at(*h->c, i);
        if (s->state == SYS_ERROR || s->state == SYS_CRASHED) mt_fmt(t, "system %s %s:\n%s\n", s->name, s->state == SYS_ERROR ? "doesn't compile" : "crashed (set aside till it's saved)", s->message);
    }
}
static struct { int n; double sum, worst; } FR;   // (the frames since state was last asked)
// keys held while an expression is true (key's `when`): looked at each frame; a session that ends, or one that fails, takes them off
static struct { char key[32], when[1500]; int player; bool down; } WHEN[4];
static void whens_run(const mcp_host *h) {
    play_state p = editor_play_state(h->ed);
    char fmt[16] = "", *line = NULL, out[2048];
    int n = 0, at[4];
    for (int i = 0; i < 4; i++) if (WHEN[i].key[0]) at[n++] = i;
    if (n && p == PLAY_PAUSED && *h->t && tl_net(*h->t))   // (online the game goes on: our player with no key held)
        for (int i = 0; i < n; i++) if (WHEN[at[i]].down) { tl_key(*h->t, WHEN[at[i]].key, false, WHEN[at[i]].player); WHEN[at[i]].down = false; }
    if (!n || p == PLAY_PAUSED) return;
    if (p == PLAY_STOPPED || !*h->t) { memset(WHEN, 0, sizeof WHEN); return; }
    for (int i = 0; i < n; i++) SDL_strlcat(fmt, "%d", sizeof fmt);   // (all in one line: compiled once, run each frame)
    SDL_asprintf(&line, "snprintf(out, cap, \"%s\"%s%s%s%s%s%s%s%s%s%s%s%s);", fmt,
                 ", (", WHEN[at[0]].when, ") ? 1 : 0", n > 1 ? ", (" : "", n > 1 ? WHEN[at[1]].when : "", n > 1 ? ") ? 1 : 0" : "",
                 n > 2 ? ", (" : "", n > 2 ? WHEN[at[2]].when : "", n > 2 ? ") ? 1 : 0" : "", n > 3 ? ", (" : "", n > 3 ? WHEN[at[3]].when : "", n > 3 ? ") ? 1 : 0" : "");
    bool ok = line && code_eval_kept(*h->c, line, (node_h){ 0 }, out, sizeof out) && (int)strlen(out) == n;
    SDL_free(line);
    for (int i = 0; i < n; i++) {
        bool on = ok && out[i] == '1';
        if (on != WHEN[at[i]].down) { tl_key(*h->t, WHEN[at[i]].key, on, WHEN[at[i]].player); WHEN[at[i]].down = on; }
    }
    if (!ok) { SDL_Log("assistant: the keys' `when`: %s", out); memset(WHEN, 0, sizeof WHEN); }
}
void mcp_frame(double ms) { FR.n++; FR.sum += ms; FR.worst = SDL_max(FR.worst, ms); }
static value tool_state(const mcp_host *h) {
    mtext t = { 0 };
    world *w = *h->w;
    if (!w || !world_dir(w)[0]) return answer("No world open. Use open.", false);
    mt_fmt(&t, "world %s, %d nodes%s\n", world_dir(w), world_node_count(w), world_changed(w) ? ", with changes not saved" : "");
    where_now(h, &t);
    if (FR.n) mt_fmt(&t, "%d frames since the last state: %.1f ms of work each (what is left waits for the next), the longest %.0f\n", FR.n, FR.sum / FR.n, FR.worst);
    FR.n = 0; FR.sum = FR.worst = 0;
    char file[1024], *locals = malloc(16384);
    int line = 0;
    if (*h->c && code_stopped(*h->c, file, sizeof file, &line)) {
        mt_fmt(&t, "stopped at a breakpoint, mid-tick: %s:%d\n", file, line);
        if (code_break_locals(*h->c, locals, 16384)) mt_fmt(&t, "its variables:\n%s\n", locals);
    }
    free(locals);
    node_h sel = editor_selected(h->ed);
    char path[1024];
    if (sel.idx && world_alive(w, sel)) { world_path(w, sel, path, sizeof path); mt_fmt(&t, "selected %s\n", path); }
    if (*h->t && tl_net(*h->t)) { net_status(tl_net(*h->t), path, sizeof path); mt_fmt(&t, "network: %s\n", path); }
    for (int i = 0; *h->c && i < code_count(*h->c); i++) {
        const code_system *s = code_at(*h->c, i);
        mt_fmt(&t, "system %s: %s", s->name, s->state == SYS_OK ? s->compiles ? "ok" : "not compiled yet" : s->state == SYS_ERROR ? "doesn't compile" : s->state == SYS_CRASHED ? "crashed" : "waiting");
        if (s->tick_ms > 0) mt_fmt(&t, ", %.2f ms a tick (peak %.2f)", s->tick_ms, s->tick_peak);
        mt_str(&t, "\n");
    }
    systems_wrong(h, &t);
    for (int i = 0; *h->c && i < code_break_count(*h->c); i++) if (code_break_at(*h->c, i, file, sizeof file, &line)) mt_fmt(&t, "breakpoint %s:%d\n", file, line);
    return answer_text(&t);
}
static value tool_get(world *w, const char *path) {
    node_h n = world_at(w, path);
    if (!n.idx) return answer("No such node (tree lists them).", true);
    mtext t = { 0 };
    for (int i = 0; i < world_ncomps(w, n); i++) {
        int k = world_comp(w, n, i);
        value v = world_to_value(w, n, k);
        char *s = value_write(&v);
        mt_fmt(&t, "%s: %s", world_kind_name(w, k), s);
        free(s);
        value_free(&v);
    }
    int kids = 0;
    for (node_h c = world_first(w, n); c.idx; c = world_next(w, c)) mt_fmt(&t, "%s%s", kids++ ? ", " : "children: ", world_name(w, c));
    if (kids) mt_str(&t, "\n");
    return answer_text(&t);
}
static value tool_shot(const mcp_host *h, bool game) {
    rd_target t = game ? *h->game : *h->ui;
    int w = 0, ht = 0;
    h->rd->target_size(h->rd, t, &w, &ht);
    uint8_t *px = w > 0 && ht > 0 ? malloc((size_t)w * ht * 4) : NULL;
    if (!px || !h->rd->read_pixels(h->rd, t, px)) { free(px); return answer("Nothing drawn yet: ask again.", true); }
    int k = 1;                            // (over 1600 wide: every k-th pixel averaged)
    while (w / k > 1600 || ht / k > 1200) k++;
    if (k > 1) {
        int nw = w / k, nh = ht / k;
        for (int y = 0; y < nh; y++) for (int x = 0; x < nw; x++) for (int c = 0; c < 4; c++) {
            int s = 0;
            for (int j = 0; j < k; j++) for (int i = 0; i < k; i++) s += px[((size_t)(y * k + j) * w + x * k + i) * 4 + c];
            px[((size_t)y * nw + x) * 4 + c] = (uint8_t)(s / (k * k));   // (behind what's still to be read)
        }
        w = nw; ht = nh;
    }
    if (!game) for (size_t i = 3; i < (size_t)w * ht * 4; i += 4) px[i] = 255;
    size_t n = 0;
    unsigned char *png = image_encode("png", px, w, ht, 0, 0, &n);
    free(px);
    if (!png) return answer("The picture couldn't be written.", true);
    char *b = base64(png, n);
    free(png);
    value r = value_obj(), list = value_list(), c = value_obj();
    value_set(&c, "type", value_str("image")); value_set(&c, "data", value_str(b)); value_set(&c, "mimeType", value_str("image/png"));
    value_push(&list, c);
    value_set(&r, "content", list);
    free(b);
    return r;
}
value mcp_call(const mcp_host *h, const char *tool, const value *a, bool at_break) {
    world *w = *h->w;
    timeline *tl = *h->t;
    mtext t = { 0 };
    play_state p = editor_play_state(h->ed);
    if (!strcmp(tool, "state")) return tool_state(h);
    if (!strcmp(tool, "screenshot")) return tool_shot(h, !strcmp(arg_s(a, "what", "window"), "game"));
    if (!strcmp(tool, "log")) {
        int most = (int)SDL_clamp(arg_n(a, "lines", 40), 1, MLOG), got = 0;
        long long after = (long long)arg_n(a, "after", 0), from = mlog_n;
        const char *has = arg_s(a, "contains", "");
        while (from > 0 && from > mlog_n - MLOG && from > after && got < most) { got += !*has || SDL_strcasestr(mlog[(from - 1) % MLOG].text, has) != NULL; from--; }
        static const char *const names[] = { "trace", "debug", "info", "warning", "error" };
        for (long long i = from; i < mlog_n; i++) if (!*has || SDL_strcasestr(mlog[i % MLOG].text, has)) mt_fmt(&t, "%lld %s: %s\n", mlog[i % MLOG].n, names[SDL_clamp(mlog[i % MLOG].level, 0, 4)], mlog[i % MLOG].text);
        return answer_text(&t);
    }
    if (!strcmp(tool, "open")) {
        char at[1200];
        const char *dir = world_there(arg_s(a, "world", ""), at, sizeof at);
        if (!dir || !*arg_s(a, "world", "")) return answer("No such folder.", true);
        if (w && world_changed(w) && p == PLAY_STOPPED) return answer("The open world has changes that aren't saved: edit save or undo them first.", true);
        if (at_break) return answer("Stopped at a breakpoint: play stop first.", true);
        editor_ask_world(h->ed, dir);
        return answer("Opening. Call state in a second or two (the log says if it can't).", false);
    }
    if (!w || !world_dir(w)[0]) return answer("No world open. Use open.", true);
    if (!strcmp(tool, "tree")) {
        node_h n = world_at(w, arg_s(a, "path", "/"));
        if (!n.idx) return answer("No such node.", true);
        int left = 600;
        tree_of(w, n, (int)arg_n(a, "depth", 4), &t, &left);
        return answer_text(&t);
    }
    if (!strcmp(tool, "get")) return tool_get(w, arg_s(a, "path", "/"));
    if (!strcmp(tool, "breakpoint")) {
        const char *file = arg_s(a, "file", "");
        int line = (int)arg_n(a, "line", 0);
        const value *on = value_get(a, "on");
        if (!*file || line < 1) return answer("A file and a line.", true);
        char full[1200];
        SDL_snprintf(full, sizeof full, "%s/%s", world_dir(w), file);
        bool set = !on || on->kind != V_BOOL || on->b;
        code_break_set(*h->c, SDL_strncmp(file, "systems/", 8) ? file : full, line, set);
        bool ok = code_break_has(*h->c, file, line) == set;
        return answer(ok ? set ? "Set." : "Taken off." : "It can't be: is that a system's file?", !ok);
    }
    if (!strcmp(tool, "play")) {
        const char *act = arg_s(a, "action", "");
        if (at_break) {
            if (!strcmp(act, "continue") || !strcmp(act, "play")) { code_break_go(*h->c, 1); return answer("Going on.", false); }
            if (!strcmp(act, "step")) { code_break_go(*h->c, 3); return answer("On to the next line (stopped mid-tick: a step is a line here). Call state.", false); }
            editor_play(h->ed, !strcmp(act, "stop") ? PLAY_STOPPED : PLAY_PAUSED);
            return answer("The tick runs to its end, then so.", false);
        }
        if (!strcmp(act, "play") || !strcmp(act, "continue")) editor_play(h->ed, PLAY_RUNNING);
        else if (!strcmp(act, "pause")) { if (p == PLAY_RUNNING) editor_play(h->ed, PLAY_PAUSED); }
        else if (!strcmp(act, "stop")) editor_play(h->ed, PLAY_STOPPED);
        else if (!strcmp(act, "step")) {
            if (p != PLAY_PAUSED) editor_play(h->ed, PLAY_PAUSED);
            if (editor_play_state(h->ed) == PLAY_PAUSED && tl_net(tl)) tl_seek(tl, SDL_min(tl_now(tl) + (int64_t)SDL_clamp(arg_n(a, "ticks", 1), 1, 36000), tl_last(tl) - 1));
            else if (editor_play_state(h->ed) == PLAY_PAUSED) h->ticks(tl, (int)SDL_clamp(arg_n(a, "ticks", 1), 1, 36000));
        } else return answer("play, pause, stop, step or continue.", true);
        where_now(h, &t);
        bool wrong = editor_play_state(h->ed) == PLAY_STOPPED && strcmp(act, "stop") != 0;
        systems_wrong(h, &t);
        value r = answer(t.s, wrong);
        free(t.s);
        return r;
    }
    if (at_break && !strcmp(tool, "console")) {   // (with the stopped function's variables)
        char *out = malloc(16384);
        bool ok = code_break_eval(*h->c, arg_s(a, "line", ""), editor_selected(h->ed), out, 16384);
        value r = answer(*out ? out : ok ? "(done)" : "(failed)", !ok);
        free(out);
        return r;
    }
    if (at_break) return answer("Stopped at a breakpoint, mid-tick: only state, tree, get, log, screenshot, console, breakpoint and play (continue, step: a line, stop) now.", true);
    if (!strcmp(tool, "seek")) {
        if (p == PLAY_STOPPED) return answer("No session: play first.", true);
        if (p == PLAY_RUNNING) editor_play(h->ed, PLAY_PAUSED);   // (online: the game goes on, this is looked at)
        tl_seek(tl, (int64_t)arg_n(a, "tick", 0));
        where_now(h, &t);
        return answer_text(&t);
    }
    if (!strcmp(tool, "key") && value_get(a, "when")) {   // (held while an expression is true: whens_run)
        const char *key = arg_s(a, "key", ""), *when = arg_s(a, "when", "");
        int player = (int)arg_n(a, "player", 1), at = -1;
        if (!*key || strlen(key) > 31) return answer("Which key?", true);
        if (strlen(when) >= sizeof WHEN[0].when) return answer("Too long.", true);
        for (int i = 0; i < 4; i++) if (WHEN[i].key[0] && WHEN[i].player == player && !strcmp(WHEN[i].key, key)) at = i;
        for (int i = 0; i < 4 && at < 0 && *when; i++) if (!WHEN[i].key[0]) at = i;
        if (at < 0) return answer(*when ? "Four keys at most." : "It wasn't.", *when != 0);
        if (*when && p != PLAY_STOPPED) {
            char out[2048];
            char *line = NULL;
            SDL_asprintf(&line, "snprintf(out, cap, \"%%d\", (%s) ? 1 : 0);", when);
            bool ok = line && code_eval(*h->c, line, (node_h){ 0 }, out, sizeof out);
            SDL_free(line);
            if (!ok) return answer(out, true);
        }
        if (WHEN[at].down && p != PLAY_STOPPED) tl_key(tl, key, false, player);
        memset(&WHEN[at], 0, sizeof WHEN[at]);
        if (*when) { SDL_strlcpy(WHEN[at].key, key, sizeof WHEN[at].key); SDL_strlcpy(WHEN[at].when, when, sizeof WHEN[at].when); WHEN[at].player = player; }
        return answer(*when ? "Held while that is true, each frame it plays, till another `when` for it (empty: none)." : "No more.", false);
    }
    if (!strcmp(tool, "key")) {
        const char *key = arg_s(a, "key", "");
        int player = (int)arg_n(a, "player", 1), ticks = (int)SDL_clamp(arg_n(a, "ticks", 0), 0, 36000);
        const value *down = value_get(a, "down");
        if (!*key || strlen(key) > 31) return answer("Which key?", true);
        if (p == PLAY_STOPPED) return answer("No session: play first.", true);
        if (ticks) {
            if (p == PLAY_RUNNING) editor_play(h->ed, PLAY_PAUSED);
            tl_key(tl, key, true, player);
            h->ticks(tl, ticks);
            tl_key(tl, key, false, player);
        } else tl_key(tl, key, !down || down->kind != V_BOOL || down->b, player);
        where_now(h, &t);
        return answer_text(&t);
    }
    if (!strcmp(tool, "quit")) {
        if (!mcp_hidden) return answer("This is the editor on the screen: its user closes it.", true);
        mcp_quits = true;
        return answer("Closing.", false);
    }
    if (!strcmp(tool, "video")) {
        char said[600];
        const char *file = arg_s(a, "file", "");
        if (*file) {
            if (!editor_video(h->ed, file, arg_n(a, "from", 0), arg_n(a, "to", 0), (int)arg_n(a, "width", 0), (int)arg_n(a, "height", 0), said, sizeof said)) return answer(said, true);
            return answer("Being made: call video with no file to know how far it is.", false);
        }
        int s = editor_video_state(h->ed, said, sizeof said);
        mt_fmt(&t, "%s%s%s", s == 0 ? "None asked for." : s == 1 ? "Under way: " : s == 2 ? "Done: " : "Failed: ", said, s ? "." : "");
        value r = answer_text(&t);
        if (s == 3) value_set(&r, "isError", value_bool(true));
        return r;
    }
    if (!strcmp(tool, "online")) {
        const char *act = arg_s(a, "action", "status"), *at = arg_s(a, "address", "");
        if (!strcmp(act, "watch")) return editor_watch(h->ed, *at ? at : NULL) ? answer("On its way: call online status in a moment (10 s at most).", false) : answer("It can't: the log says why.", true);
        if (!strcmp(act, "host") || !strcmp(act, "join")) {
            if (!editor_net(h->ed, act[0] == 'h', act[0] == 'h' || !*at ? NULL : at)) return answer("It can't: the log says why.", true);
            if (act[0] == 'j') return answer("Joining: call online status in a moment (10 s at most).", false);
        } else if (!strcmp(act, "leave")) { editor_net_leave(h->ed); return answer("Left: the game goes on alone.", false); }
        net *n = *h->t ? tl_net(*h->t) : NULL;
        if (!n) return answer("Not online.", strcmp(act, "status") != 0);
        if (!strcmp(act, "kick") && !net_kick(n, (int)arg_n(a, "player", 0))) return answer("No such player, or not the host.", true);
        char at2[256];
        net_status(n, at2, sizeof at2);
        mt_fmt(&t, "%s\n", at2);
        for (int i = 1; i <= NET_SEATS; i++) if (net_seated(n, i)) {
            char id[24] = "";
            net_id(n, i, id, sizeof id);
            mt_fmt(&t, "%s %d%s%s, %.0f ms%s%s\n", i > NET_PLAYERS ? "watching, seat" : "player", i, i == 1 ? ", the host" : "", i == net_me(n) ? " (this one)" : "", net_rtt(n, i) * 1000, *id ? ", " : "", id);
        }
        return answer_text(&t);
    }
    if (!strcmp(tool, "console")) {
        char *out = malloc(16384);
        if (p == PLAY_STOPPED) world_commit(w, "assistant: console");
        bool ok = code_eval(*h->c, arg_s(a, "line", ""), editor_selected(h->ed), out, 16384);
        if (p == PLAY_STOPPED) world_commit(w, "");
        value r = answer(*out ? out : ok ? "(done)" : "(failed)", !ok);
        free(out);
        return r;
    }
    if (!strcmp(tool, "edit")) {
        const char *act = arg_s(a, "action", "");
        if (p != PLAY_STOPPED) return answer("Not while playing: play stop first.", true);
        if (!strcmp(act, "save")) { editor_save(h->ed); return answer(world_changed(w) ? "Not saved (the log says why)." : "Saved.", world_changed(w)); }
        bool undo = !strcmp(act, "undo");
        const char *what = undo ? world_undo_label(w) : world_redo_label(w);
        if (!*what && (undo ? world_undo_depth(w) == 0 : true)) return answer("Nothing to.", true);
        mt_fmt(&t, "%s: %s", undo ? "Undone" : "Redone", what);
        if (undo) editor_undo(h->ed); else editor_redo(h->ed);
        return answer_text(&t);
    }
    const char *path = arg_s(a, "path", ""), *comp = arg_s(a, "component", "");
    if (!strcmp(tool, "set")) {
        const value *v = value_get(a, "value");
        if (path[0] != '/' || !*comp || !v) return answer("A path from /, a component, a value.", true);
        for (const char *c = comp; *c; c++) if (*c == '/' || *c == '\\' || *c == '.' || (unsigned char)*c < 0x20) return answer("Not a component's name.", true);
        char label[64], err[256] = "";
        SDL_snprintf(label, sizeof label, "assistant: %.40s", comp);
        if (p == PLAY_STOPPED) world_commit(w, label);
        node_h n = world_at(w, path);
        if (!n.idx) n = world_spawn(w, path);
        int k = n.idx ? world_kind(w, comp, true) : -1;
        if (k < 0) return answer("It can't be made.", true);
        if (!world_has(w, n, k)) world_attach(w, n, k);
        bool ok = world_assign_value(w, n, k, v, err, sizeof err);
        if (p == PLAY_STOPPED) world_commit(w, "");
        if (!ok) return answer(err, true);
        value now = world_to_value(w, n, k);
        char *s = value_write(&now);
        mt_fmt(&t, "%s %s is now %s", path, comp, s);
        free(s);
        value_free(&now);
        return answer_text(&t);
    }
    if (!strcmp(tool, "unset")) {
        node_h n = world_at(w, path);
        if (!n.idx || (!*comp && n.idx == world_root(w).idx)) return answer("No such node.", true);
        int k = *comp ? world_kind(w, comp, false) : -1;
        if (*comp && (k < 0 || !world_has(w, n, k))) return answer("It has no such component.", true);
        if (p == PLAY_STOPPED) world_commit(w, "assistant: remove");
        if (*comp) world_detach(w, n, k); else world_remove(w, n);
        if (p == PLAY_STOPPED) world_commit(w, "");
        return answer("Removed.", false);
    }
    return answer("No such tool.", true);
}

// ---- the editor's side: a line in (its password first, then { name, arguments }), a line out ----

typedef struct mconn { intptr_t s; bool in; char *buf; int n, cap; char *out; int on, oat; Uint64 at; } mconn;
static struct { intptr_t l; int port; char pass[40]; mconn c[4]; Uint64 asked; } MC = { .l = TCP_NONE };
static bool secret(char *out, int n) {    // n hex digits
    uint8_t b[32];
    if (n > 64 || !review_random(b, (size_t)n / 2)) return false;
    for (int i = 0; i < n / 2; i++) SDL_snprintf(out + i * 2, 3, "%02x", b[i]);
    return true;
}
static bool mcp_file(char *out, size_t cap, bool hidden) {
    char *pref = SDL_GetPrefPath("Replay2", "assistant");
    if (!pref) return false;
    SDL_snprintf(out, cap, "%s%s.json5", pref, hidden ? "headless" : "editor");
    SDL_free(pref);
    return true;
}
bool mcp_on(void) { return MC.l != TCP_NONE; }
void mcp_headless(void) { mcp_hidden = true; mcp_heard_at = SDL_GetTicks(); }
bool mcp_done(void) { return mcp_quits || (mcp_hidden && SDL_GetTicks() - mcp_heard_at > 60000); }   // (told to end; or nobody there for a minute: nothing would show it's still running)
bool mcp_busy(void) { return MC.asked && SDL_GetTicks() - MC.asked < 5000; }
bool mcp_start(void) {
    if (mcp_on()) return true;
    char file[1100], text[128];
    if (!mcp_file(file, sizeof file, mcp_hidden) || (MC.l = tcp_listen(&MC.port)) == TCP_NONE) { SDL_Log("assistant: can't listen on this computer"); return false; }
    for (int i = 0; i < 4; i++) MC.c[i].s = TCP_NONE;
    if (!secret(MC.pass, 32)) { mcp_stop(); SDL_Log("assistant: no random numbers here for a password: off"); return false; }
    SDL_snprintf(text, sizeof text, "{ port: %d, pass: \"%s\" }\n", MC.port, MC.pass);
    SDL_RemovePath(file);
#if !defined(_WIN32)
    mode_t was = umask(077);              // (the file: its owner's only)
#endif
    bool saved = SDL_SaveFile(file, text, strlen(text));
#if !defined(_WIN32)
    umask(was);
#endif
    if (!saved) { mcp_stop(); SDL_Log("assistant: can't write %s", file); return false; }
    SDL_Log("assistant: it can drive this editor (MCP: set `replay --mcp` as a server in it)");
    return true;
}

// ---- Claude's desktop app: an extension (.mcpb: a zip with a manifest and a server) that runs this program with --mcp, so
// that adding it is a click there, no file edited. Its server is a few lines of the JavaScript the app itself runs ----
static void zip_16(mtext *z, unsigned v) { char b[2] = { (char)v, (char)(v >> 8) }; mt_put(z, b, 2); }
static void zip_32(mtext *z, Uint32 v) { zip_16(z, v & 0xffff); zip_16(z, v >> 16); }
static void zip_add(mtext *z, mtext *dir, const char *name, const void *data, size_t n) {   // (kept as it is, not packed)
    Uint32 crc = SDL_crc32(0, data, n), at = (Uint32)z->n;
    unsigned len = (unsigned)strlen(name);
    for (int k = 0; k < 2; k++) {         // (its own heading, and the one in the list at the end)
        mtext *t = k ? dir : z;
        zip_32(t, k ? 0x02014b50 : 0x04034b50);
        if (k) zip_16(t, 20);
        zip_16(t, 20); zip_16(t, 0); zip_16(t, 0); zip_16(t, 0); zip_16(t, 0x21);   // (1 January 1980)
        zip_32(t, crc); zip_32(t, (Uint32)n); zip_32(t, (Uint32)n); zip_16(t, len); zip_16(t, 0);
        if (k) { zip_16(t, 0); zip_16(t, 0); zip_16(t, 0); zip_32(t, 0); zip_32(t, at); }
        mt_put(t, name, len);
        if (!k) mt_put(t, data, n);
    }
}
static const char LAUNCH[] =
"// runs Replay2's own MCP server (replay --mcp): what comes in goes to it, what it says goes out\n"
"const { spawn } = require('child_process'), fs = require('fs'), path = require('path'), os = require('os');\n"
"const home = os.homedir(), kept = process.platform === 'win32' ? process.env.APPDATA || path.join(home, 'AppData', 'Roaming')\n"
"  : process.platform === 'darwin' ? path.join(home, 'Library', 'Application Support') : process.env.XDG_DATA_HOME || path.join(home, '.local', 'share');\n"
"let last = '';                            // (the editor says where it is each time it starts)\n"
"try { last = fs.readFileSync(path.join(kept, 'Replay2', 'assistant', 'program.txt'), 'utf8').trim(); } catch (e) {}\n"
"const exe = [process.argv[2], last].find(f => { try { return f && fs.statSync(f).isFile(); } catch (e) { return false; } });\n"
"if (!exe) { console.error('Replay2 is not found: start its editor once, then turn this extension off and on (or choose the program in its settings)'); process.exit(1); }\n"
"const p = spawn(exe, ['--mcp'], { stdio: ['pipe', 'pipe', 'pipe'], windowsHide: true });\n"
"p.on('error', e => { console.error(exe + ': ' + e.message); process.exit(1); });\n"
"p.on('exit', c => process.exit(c || 0));\n"
"p.stdin.on('error', () => {});\n"
"process.stdin.pipe(p.stdin);\n"
"p.stdout.pipe(process.stdout);\n"
"p.stderr.pipe(process.stderr);\n"
"for (const s of ['SIGINT', 'SIGTERM']) process.on(s, () => p.kill());\n";
void mcp_here(void) {                     // where this program is, for that
    char *pref = SDL_GetPrefPath("Replay2", "assistant"), file[1200], exe[1200];
    const char *base = SDL_GetBasePath();
#if defined(_WIN32)
    SDL_snprintf(exe, sizeof exe, "%sreplay.exe", base ? base : "");
#else
    SDL_snprintf(exe, sizeof exe, "%sreplay", base ? base : "");
#endif
    SDL_snprintf(file, sizeof file, "%sprogram.txt", pref ? pref : "");
    char *was = pref ? SDL_LoadFile(file, NULL) : NULL;
    if (pref && SDL_GetPathInfo(exe, NULL) && (!was || strcmp(was, exe))) SDL_SaveFile(file, exe, strlen(exe));
    SDL_free(was); SDL_free(pref);
}
bool mcp_extension(const char *out) {
    char err[200];
    value m, tools = value_null();
    static const char *const M =
        "{ manifest_version: '0.3', name: 'replay2', display_name: 'Replay\xc2\xb2', version: '1.0.0', author: { name: 'r-lyeh', url: 'https://github.com/r-lyeh/replay2' },"
        " description: 'Drives the Replay\xc2\xb2 editor that is open: worlds, code, play, screenshots, the log.',"
        " server: { type: 'node', entry_point: 'server/index.js' },"
        " user_config: { program: { type: 'file', title: 'The Replay\xc2\xb2 program', description: 'Only if it is not found: replay.exe. (Empty: the one last started.)', required: false } }, compatibility: { platforms: ['win32', 'darwin', 'linux'] } }";
    if (!value_parse(M, &m, err, sizeof err)) return false;
    value list = value_list();
    if (value_parse(TOOLS, &tools, err, sizeof err)) for (int i = 0; i < tools.count; i++) {
        const value *n = value_get(&tools.items[i], "name"), *d = value_get(&tools.items[i], "description");
        value t = value_obj();
        value_set(&t, "name", value_copy(n)); value_set(&t, "description", value_copy(d));
        value_push(&list, t);
    }
    value_free(&tools);
    value_set(&m, "tools", list);
    value c = value_obj(), args = value_list(), sv = value_copy(value_get(&m, "server"));
    value_push(&args, value_str("${__dirname}/server/index.js")); value_push(&args, value_str("${user_config.program}"));
    value_set(&c, "command", value_str("node")); value_set(&c, "args", args);
    value_set(&sv, "mcp_config", c);
    value_set(&m, "server", sv);
    char icon[1200];
    const char *base = SDL_GetBasePath();
    size_t ni = 0;
    SDL_snprintf(icon, sizeof icon, "%sreplay.png", base ? base : "");
    void *png = SDL_LoadFile(icon, &ni);
    if (png) value_set(&m, "icon", value_str("icon.png"));
    char *js = json_write(&m);
    value_free(&m);
    mtext z = { 0 }, dir = { 0 };
    zip_add(&z, &dir, "manifest.json", js, strlen(js));
    zip_add(&z, &dir, "server/index.js", LAUNCH, sizeof LAUNCH - 1);
    if (png) zip_add(&z, &dir, "icon.png", png, ni);
    SDL_free(png);
    free(js);
    Uint32 at = (Uint32)z.n, len = (Uint32)dir.n;
    unsigned files = png ? 3 : 2;
    mt_put(&z, dir.s, dir.n);
    zip_32(&z, 0x06054b50); zip_32(&z, 0); zip_16(&z, files); zip_16(&z, files); zip_32(&z, len); zip_32(&z, at); zip_16(&z, 0);
    bool ok = SDL_SaveFile(out, z.s, z.n);
    free(z.s); free(dir.s);
    return ok;
}
static void conn_close(mconn *c) { tcp_close(c->s); free(c->buf); free(c->out); memset(c, 0, sizeof *c); c->s = TCP_NONE; }
void mcp_stop(void) {
    if (!mcp_on()) return;
    for (int i = 0; i < 4; i++) conn_close(&MC.c[i]);
    tcp_close(MC.l);
    MC.l = TCP_NONE;
    char file[1100], now[160];            // (its file, if it's still ours: another editor may have written its own)
    size_t n = 0;
    if (mcp_file(file, sizeof file, mcp_hidden)) {
        char *s = SDL_LoadFile(file, &n);
        SDL_snprintf(now, sizeof now, "\"%s\"", MC.pass);
        if (s && strstr(s, now)) SDL_RemovePath(file);
        SDL_free(s);
    }
}
static void conn_say(mconn *c, const value *v) {
    char *s = json_write(v);
    size_t n = strlen(s);
    c->out = realloc(c->out, (size_t)c->on + n + 1);
    memcpy(c->out + c->on, s, n);
    c->out[c->on + n] = '\n';
    c->on += (int)n + 1;
    free(s);
}
void mcp_poll(const mcp_host *h, bool at_break) {
    if (!mcp_on()) return;
    if (!at_break) whens_run(h);
    for (intptr_t s; (s = tcp_accept(MC.l)) != TCP_NONE; ) {
        int i = 0;
        while (i < 4 && MC.c[i].s != TCP_NONE) i++;
        if (i == 4) { tcp_close(s); break; }
        MC.c[i].s = s; MC.c[i].at = SDL_GetTicks();
    }
    for (int i = 0; i < 4; i++) {
        mconn *c = &MC.c[i];
        if (c->s == TCP_NONE) continue;
        if (c->in) mcp_heard_at = SDL_GetTicks();
        bool gone = false;
        for (;;) {
            if (c->cap - c->n < 4096) { c->cap = c->cap ? c->cap * 2 : 8192; c->buf = realloc(c->buf, (size_t)c->cap); }
            int k = tcp_recv(c->s, c->buf + c->n, c->cap - c->n - 1);
            if (k < 0) gone = true;
            if (k <= 0) break;
            c->n += k;
            if (c->n > (c->in ? 4 << 20 : 256)) { gone = true; break; }   // (before the password: a short line)
        }
        if (!c->in && SDL_GetTicks() - c->at > 3000) gone = true;
        c->buf[c->n] = 0;
        char *nl = gone ? NULL : memchr(c->buf, '\n', (size_t)c->n);
        if (nl) {                         // (one a frame)
            *nl = 0;
            if (!c->in) {
                int diff = strlen(c->buf) != strlen(MC.pass);   // (all of it compared, whatever differs)
                for (size_t k = 0; !diff && MC.pass[k]; k++) diff |= c->buf[k] ^ MC.pass[k];
                if (diff) gone = true; else c->in = true;
            } else {
                value m, r;
                char err[128];
                MC.asked = SDL_GetTicks();
                if (value_parse(c->buf, &m, err, sizeof err)) {
                    r = mcp_call(h, arg_s(&m, "name", ""), value_get(&m, "arguments"), at_break);
                    value_free(&m);
                } else r = answer("The request can't be read.", true);
                conn_say(c, &r);
                value_free(&r);
            }
            int used = (int)(nl - c->buf) + 1;
            memmove(c->buf, nl + 1, (size_t)(c->n - used));
            c->n -= used;
        }
        while (!gone && c->oat < c->on) {
            int k = tcp_send(c->s, c->out + c->oat, SDL_min(c->on - c->oat, 65536));
            if (k < 0) gone = true;
            if (k <= 0) break;
            c->oat += k;
        }
        if (c->oat == c->on) c->on = c->oat = 0;
        if (gone) conn_close(c);
    }
}

// ---- the assistant's side: `replay --mcp` ----

static intptr_t bridge_connect(bool hidden) {
    char file[1100];
    if (!mcp_file(file, sizeof file, hidden)) return TCP_NONE;
    char *text = SDL_LoadFile(file, NULL);
    value v = value_null();
    intptr_t s = TCP_NONE;
    if (text && value_parse(text, &v, NULL, 0)) {
        const char *pass = arg_s(&v, "pass", "");
        s = tcp_connect((int)arg_n(&v, "port", 0));
        if (s != TCP_NONE) { tcp_send(s, pass, (int)strlen(pass)); tcp_send(s, "\n", 1); }
    }
    value_free(&v);
    SDL_free(text);
    return s;
}
static char *bridge_ask(intptr_t *s, const char *line, Uint64 wait_ms) {   // a line there, its answer (malloc'd); NULL: it's gone
    size_t n = strlen(line), at = 0;
    Uint64 t0 = SDL_GetTicks();
    while (at <= n) {
        int k = at < n ? tcp_send(*s, line + at, (int)SDL_min(n - at, 65536)) : tcp_send(*s, "\n", 1);
        if (k < 0 || SDL_GetTicks() - t0 > wait_ms) return NULL;
        if (!k) SDL_Delay(1);
        at += (size_t)k;
    }
    mtext t = { 0 };
    char *buf = malloc(65536);
    while (SDL_GetTicks() - t0 < wait_ms) {
        int k = tcp_recv(*s, buf, 65536);
        if (k < 0) break;
        if (!k) { SDL_Delay(2); continue; }
        mt_put(&t, buf, (size_t)k);
        if (t.s[t.n - 1] == '\n') { t.s[t.n - 1] = 0; free(buf); return t.s; }
    }
    free(buf);
    free(t.s);
    return NULL;
}
static void bridge_reply(const value *id, const char *key, value v) {
    value r = value_obj();
    value_set(&r, "jsonrpc", value_str("2.0"));
    value_set(&r, "id", value_copy(id));
    value_set(&r, key, v);
    char *s = json_write(&r);
    fputs(s, stdout);
    fputc('\n', stdout);
    fflush(stdout);
    free(s);
    value_free(&r);
}
#if defined(_WIN32)
int __cdecl _setmode(int fd, int mode);
#endif
static value bridge_build(const value *a) {   // (here, not in an editor: none needs to be open)
    const value *f = a ? value_get(a, "fast") : NULL;
    static bool going;
    if (!going) {
        if (!build_can()) return answer("Its sources aren't beside it.", true);
        if (!build_start(f && f->kind == V_BOOL && f->b)) return answer("It can't be started.", true);
        going = true;
    }
    for (int i = 0; i < 400 && build_state() == 1; i++) SDL_Delay(100);   // (40 s a call: an assistant's app waits a minute)
    if (build_state() == 1) return answer("Still building: call build again.", false);
    going = false;
    bool ok = false;
    char *out = build_take(&ok);
    size_t n = out ? strlen(out) : 0;
    mtext t = { 0 };
    mt_fmt(&t, "%s\n%s", ok ? "Built. An editor opened from now on is the new one (quit, then open headless; the one on the screen: its user starts it again)." : "It didn't build; the program is as it was.", n > 6000 ? out + n - 6000 : out ? out : "");
    SDL_free(out);
    value r = answer(t.s, !ok);
    free(t.s);
    return r;
}
int mcp_bridge(const char *exe) {
#if defined(_WIN32)
    _setmode(0, 0x8000); _setmode(1, 0x8000);   // (binary: lines end in \n)
#endif
    intptr_t s = TCP_NONE;
    bool hidden = false;                  // (which editor: the one on the screen, or ours with no window)
    mtext line = { 0 };
    for (int c; (c = getchar()) != EOF; ) {
        if (c != '\n') { char ch = (char)c; if (line.n < 4 << 20) mt_put(&line, &ch, 1); continue; }
        if (!line.n) continue;
        value m;
        char err[256];
        bool ok = value_parse(line.s, &m, err, sizeof err) && m.kind == V_OBJ;
        line.n = 0;
        const value *id = ok ? value_get(&m, "id") : NULL, *params = ok ? value_get(&m, "params") : NULL;
        const char *method = ok ? arg_s(&m, "method", "") : "";
        value none = value_null();
        if (!ok) {
            value e = value_obj();
            value_set(&e, "code", value_num(-32700)); value_set(&e, "message", value_str("not JSON"));
            bridge_reply(&none, "error", e);
        } else if (!id) {}                // (a notification: nothing to say)
        else if (!strcmp(method, "initialize")) {
            value r, caps;
            value_parse("{ tools: {} }", &caps, NULL, 0);
            value_parse("{ name: 'replay2', title: 'Replay\xc2\xb2', version: '0.1.0' }", &r, NULL, 0);
            value o = value_obj();
            value_set(&o, "protocolVersion", value_str(arg_s(params, "protocolVersion", "2025-06-18")));
            value_set(&o, "capabilities", caps);
            value_set(&o, "serverInfo", r);
            value_set(&o, "instructions", value_str("Drives the running Replay\xc2\xb2 editor. Start with state. Worlds are folders: a node a folder, a component a .json5 file, systems in systems/<name>/system.c2 (C\xc2\xb2); save a system's file and the editor compiles it at once (log, state say how). step and key run ticks at once, so a behaviour can be checked by its numbers (get, console) and by a screenshot."));
            bridge_reply(id, "result", o);
        } else if (!strcmp(method, "ping")) bridge_reply(id, "result", value_obj());
        else if (!strcmp(method, "tools/list")) {
            value o = value_obj(), list;
            if (!value_parse(TOOLS, &list, err, sizeof err)) { fprintf(stderr, "mcp: %s\n", err); list = value_list(); }
            value_set(&o, "tools", list);
            bridge_reply(id, "result", o);
        } else if (!strcmp(method, "tools/call")) {
            value nobody = value_obj();
            char *ask = json_write(params ? params : &nobody), *got = NULL;
            bool open = !strcmp(arg_s(params, "name", ""), "open"), started = false;
            const value *hv = open ? value_get(value_get(params, "arguments"), "headless") : NULL;
            if (hv && hv->kind == V_BOOL && hv->b != hidden) { hidden = hv->b; if (s != TCP_NONE) tcp_close(s); s = TCP_NONE; }
            if (!strcmp(arg_s(params, "name", ""), "build")) {
                value r = bridge_build(value_get(params, "arguments"));
                bridge_reply(id, "result", r);
                free(ask);
                if (ok) value_free(&m);
                continue;
            }
            for (int go = 0; go < 2 && !got; go++) {   // (an editor closed and another opened since: once more)
                if (s == TCP_NONE) s = bridge_connect(hidden);
                if (s == TCP_NONE && open && exe) {   // (none: started, with that world)
                    char at[1200];
                    const char *dir = world_there(arg_s(value_get(params, "arguments"), "world", ""), at, sizeof at);
                    char prog[1200];              // (whole: we may be anywhere; the one built last, not us set aside)
                    build_exe(prog, sizeof prog);
                    if (!SDL_GetPathInfo(prog, NULL)) SDL_strlcpy(prog, exe, sizeof prog);
                    const char *args[] = { prog, hidden ? "--hidden" : "--assistant", dir, NULL };
                    SDL_PropertiesID pr = SDL_CreateProperties();   // (its own: our output is the assistant's)
                    SDL_SetPointerProperty(pr, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
                    SDL_SetNumberProperty(pr, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
                    SDL_SetNumberProperty(pr, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_NULL);
                    SDL_SetNumberProperty(pr, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
                    SDL_SetBooleanProperty(pr, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
                    SDL_Process *p = SDL_CreateProcessWithProperties(pr);
                    SDL_DestroyProperties(pr);
                    SDL_DestroyProcess(p);
                    if (!p) fprintf(stderr, "mcp: %s: %s\n", prog, SDL_GetError());
                    for (int i = 0; p && i < 200 && s == TCP_NONE; i++) { SDL_Delay(100); s = bridge_connect(hidden); }
                    started = s != TCP_NONE;
                    if (started) break;
                }
                if (s == TCP_NONE) break;
                got = bridge_ask(&s, ask, 120000);
                if (!got) { tcp_close(s); s = TCP_NONE; }
            }
            value r;
            if (started) r = answer("An editor was started with it. Call state in a second or two.", false);
            else if (!got) r = answer("No editor is listening. In Replay\xc2\xb2: Help > Let an assistant drive it (MCP). Or use open with a world: it starts one.", true);
            else if (!value_parse(got, &r, err, sizeof err)) r = answer("The editor's answer couldn't be read.", true);
            bridge_reply(id, "result", r);
            free(ask);
            free(got);
        } else {
            value e = value_obj();
            value_set(&e, "code", value_num(-32601)); value_set(&e, "message", value_str("no such method"));
            bridge_reply(id, "error", e);
        }
        if (ok) value_free(&m);
    }
    tcp_close(s);
    free(line.s);
    return 0;
}
