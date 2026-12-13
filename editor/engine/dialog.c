// dialog.c: .dialog files read and run (dialog.h): Replay's runtime/dialog.lua in C
#include "dialog.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

static char *dlg__dup(const char *s, int n) { char *r = malloc((size_t)n + 1); memcpy(r, s, (size_t)n); r[n] = 0; return r; }
static void dlg__add(dlg_line *L, int kind, const char *s, int n, double wait) {
    if (kind == DLG_TEXT && n <= 0) return;
    L->parts = realloc(L->parts, sizeof *L->parts * (size_t)(L->nparts + 1));
    L->parts[L->nparts++] = (dlg_part){ kind, s ? dlg__dup(s, n) : NULL, wait };
}
static bool dlg__word(char c) { return isalnum((unsigned char)c) || c == '_'; }
static bool dlg__word0(char c) { return isalpha((unsigned char)c) || c == '_'; }
// a line's text -> its parts
static void dlg__parts(dlg_line *L, const char *t) {
    int i = 0, n = (int)strlen(t), from = 0;
    while (i < n) {
        if (t[i] == '{') {
            const char *e = strchr(t + i, '}');
            if (e) {
                dlg__add(L, DLG_TEXT, t + from, i - from, 0);
                int len = (int)(e - (t + i)) - 1;
                char in[64]; snprintf(in, sizeof in, "%.*s", len < 63 ? len : 63, t + i + 1);
                if (!strcmp(in, "...")) for (int k = 0; k < 3; k++) { dlg__add(L, DLG_TEXT, ".", 1, 0); dlg__add(L, DLG_WAIT, NULL, 0, 0.25); }
                else { double w = 0.5; char *p = in; while (*p == ' ') p++; if (!strncmp(p, "wait", 4)) { double v = atof(p + 4); if (v > 0) w = v; } dlg__add(L, DLG_WAIT, NULL, 0, w); }
                i = (int)(e - t) + 1; from = i; continue;
            }
        } else if (t[i] == ':' && i + 1 < n && dlg__word0(t[i + 1])) {
            int j = i + 1; while (j < n && dlg__word(t[j])) j++;
            if (j < n && t[j] == ':') { dlg__add(L, DLG_TEXT, t + from, i - from, 0); dlg__add(L, DLG_EMOTE, t + i + 1, j - i - 1, 0); i = j + 1; from = i; continue; }
        } else if (t[i] == '#' && i + 1 < n && dlg__word0(t[i + 1])) {
            int j = i + 1; while (j < n && dlg__word(t[j])) j++;
            dlg__add(L, DLG_TEXT, t + from, i - from, 0); dlg__add(L, DLG_TOPIC, t + i + 1, j - i - 1, 0); i = j; from = i; continue;
        }
        i++;
    }
    dlg__add(L, DLG_TEXT, t + from, n - from, 0);
}
static char *dlg__trim(char *s) { while (*s && isspace((unsigned char)*s)) s++; char *e = s + strlen(s); while (e > s && isspace((unsigned char)e[-1])) *--e = 0; return s; }

bool dialog_parse(dialog *d, const char *text) {
    memset(d, 0, sizeof *d);
    d->start = -1;
    int row = 0, scene = 1;
    const char *p = text ? text : "";
    while (*p) {
        const char *e = strchr(p, '\n');
        int len = e ? (int)(e - p) : (int)strlen(p);
        char buf[2048]; snprintf(buf, sizeof buf, "%.*s", len < 2047 ? len : 2047, p);
        p += len + (e ? 1 : 0);
        row++;
        char *c = strstr(buf, "//"); if (c) *c = 0;
        char *s = dlg__trim(buf);
        if (!*s) continue;
        if (s[0] == '-' && s[1] == '-') { bool all = true; for (char *q = s; *q; q++) if (*q != '-') all = false; if (all) { scene++; continue; } }
        dlg_line L = { .n = -1, .row = row, .scene = scene, .next = -1 };
        if (isdigit((unsigned char)s[0])) {
            char *q = s; while (isdigit((unsigned char)*q)) q++;
            if (*q && !isspace((unsigned char)*q)) { snprintf(d->err, sizeof d->err, "%d: not a line", row); continue; }
            L.n = atoi(s);
            char *rest = dlg__trim(q);
            int rl = (int)strlen(rest);
            if (rl && rest[rl - 1] == ']' && strrchr(rest, '[')) {   // [1,2]: the player's choices
                char *b = strrchr(rest, '[');
                for (char *x = b + 1; *x && *x != ']'; ) { if (isdigit((unsigned char)*x)) { L.choices = realloc(L.choices, sizeof(int) * (size_t)(L.nchoices + 1)); L.choices[L.nchoices++] = (int)strtol(x, &x, 10); } else x++; }
                *b = 0; rest = dlg__trim(rest);
                if (!L.choices) L.choices = malloc(sizeof(int));
            } else {
                char *a = strstr(rest, "->");
                if (a) { char *last = a; while ((a = strstr(last + 2, "->"))) last = a; char *num = dlg__trim(last + 2); bool ok = *num != 0; for (char *x = num; *x; x++) if (!isdigit((unsigned char)*x)) ok = false; if (ok) { L.next = atoi(num); *last = 0; rest = dlg__trim(rest); } }
            }
            dlg__parts(&L, rest);
            if (dialog_line(d, L.n)) { snprintf(d->err, sizeof d->err, "%d: line %d again (the first one counts)", row, L.n); free(L.choices); continue; }
            if (d->start < 0) d->start = L.n;
        } else if (s[0] == '#' && dlg__word0(s[1])) {
            char *q = s + 1; while (dlg__word(*q)) q++;
            L.topic = dlg__dup(s + 1, (int)(q - s - 1));
            dlg__parts(&L, dlg__trim(q));
        } else { snprintf(d->err, sizeof d->err, "%d: not a line: a number first (or #topic)", row); continue; }
        d->lines = realloc(d->lines, sizeof *d->lines * (size_t)(d->nlines + 1));
        d->lines[d->nlines++] = L;
    }
    if (d->start < 0) d->start = 0;
    return d->nlines > 0;
}
void dialog_free(dialog *d) {
    for (int i = 0; i < d->nlines; i++) {
        for (int j = 0; j < d->lines[i].nparts; j++) free(d->lines[i].parts[j].text);
        free(d->lines[i].parts); free(d->lines[i].choices); free(d->lines[i].topic);
    }
    free(d->lines);
    memset(d, 0, sizeof *d);
}
const dlg_line *dialog_line(const dialog *d, int n) { for (int i = 0; i < d->nlines; i++) if (!d->lines[i].topic && d->lines[i].n == n) return &d->lines[i]; return NULL; }
const dlg_line *dialog_topic(const dialog *d, const char *name) { for (int i = 0; i < d->nlines; i++) if (d->lines[i].topic && !strcmp(d->lines[i].topic, name)) return &d->lines[i]; return NULL; }

// the state's fields
static double st_num(const value *st, const char *k, double def) { const value *v = value_get(st, k); return v && v->kind == V_NUM ? v->n : def; }
static void st_set(value *st, const char *k, double n) { value_set(st, k, value_num(n)); }
static value *st_known(value *st) { value *k = value_get(st, "known"); if (!k || k->kind != V_OBJ) k = value_set(st, "known", value_obj()); return k; }
static bool st_knows(const value *st, const char *t) { const value *k = value_get(st, "known"); const value *v = k ? value_get(k, t) : NULL; return v && !(v->kind == V_BOOL && !v->b) && v->kind != V_NULL; }
static void st_learn(value *st, const char *t) { value_set(st_known(st), t, value_bool(true)); }
static const dlg_line *st_line(const dialog *d, const value *st, bool *ask) {
    const value *at = value_get(st, "at");
    *ask = false;
    if (at && at->kind == V_STR) { if (!strcmp(at->s, "?")) { *ask = true; return NULL; } return dialog_topic(d, at->s[0] == '#' ? at->s + 1 : at->s); }
    return at && at->kind == V_NUM ? dialog_line(d, (int)at->n) : NULL;
}
static void go_n(value *st, int n) { st_set(st, "at", n); st_set(st, "part", 1); st_set(st, "typed", 0); st_set(st, "shown", 0); st_set(st, "wait", 0); st_set(st, "pick", 1); value_del(st, "emote"); }
static void go_s(value *st, const char *s) { go_n(st, 0); value_set(st, "at", value_str(s)); }
static int topics_known(const dialog *d, const value *st, const char **out, int max) {   // (sorted)
    int n = 0;
    for (int i = 0; i < d->nlines && n < max; i++) if (d->lines[i].topic && st_knows(st, d->lines[i].topic)) out[n++] = d->lines[i].topic;
    for (int i = 1; i < n; i++) for (int j = i; j > 0 && strcmp(out[j - 1], out[j]) > 0; j--) { const char *t = out[j]; out[j] = out[j - 1]; out[j - 1] = t; }
    return n;
}
static void plain(const dlg_line *L, char *out, int cap) {
    int o = 0;
    out[0] = 0;
    for (int i = 0; L && i < L->nparts; i++) {
        if (L->parts[i].kind != DLG_TEXT && L->parts[i].kind != DLG_TOPIC) continue;
        for (const char *s = L->parts[i].text; *s && o < cap - 1; s++) {
            if (isspace((unsigned char)*s)) { if (o > 0 && out[o - 1] != ' ') out[o++] = ' '; else if (o == 0) out[o++] = ' '; }
            else out[o++] = *s;
        }
    }
    out[o] = 0;
}

void dialog_begin(const dialog *d, value *st) {
    st_known(st);
    value_set(st, "done", value_bool(false));
    const value *s = value_get(st, "start");
    go_n(st, s && s->kind == V_NUM ? (int)s->n : d->start);
}
bool dialog_update(const dialog *d, value *st, double dt, double cps) {
    bool ask;
    const dlg_line *L = st_line(d, st, &ask);
    const value *dn = value_get(st, "done");
    if (!L || (dn && dn->kind == V_BOOL && dn->b)) return false;
    double wait = st_num(st, "wait", 0);
    if (wait > 0) { st_set(st, "wait", wait - dt); return true; }
    double budget = dt * (cps > 0 ? cps : 40);
    int part = (int)st_num(st, "part", 1), typed = (int)st_num(st, "typed", 0), shown = (int)st_num(st, "shown", 0);
    bool r = true;
    while (budget > 0) {
        if (part < 1 || part > L->nparts) { r = false; break; }
        const dlg_part *p = &L->parts[part - 1];
        if (p->kind == DLG_WAIT) { st_set(st, "wait", p->wait); part++; break; }
        if (p->kind == DLG_EMOTE) { value_set(st, "emote", value_str(p->text)); part++; continue; }
        if (p->kind == DLG_TOPIC) st_learn(st, p->text);
        int left = (int)strlen(p->text) - typed, take = (int)budget + ((double)(int)budget < budget ? 1 : 0);
        if (take > left) take = left;
        typed += take; shown += take; budget -= take;
        if (typed >= (int)strlen(p->text)) { part++; typed = 0; }
    }
    st_set(st, "part", part); st_set(st, "typed", typed); st_set(st, "shown", shown);
    return r;
}
bool dialog_typing(const dialog *d, value *st) {
    bool ask;
    const dlg_line *L = st_line(d, st, &ask);
    return L && (int)st_num(st, "part", 1) <= L->nparts;
}
void dialog_typed(const dialog *d, const value *st, char *out, int cap) {
    bool ask;
    const dlg_line *L = st_line(d, st, &ask);
    plain(L, out, cap);
    int shown = (int)st_num(st, "shown", 0);
    if (shown >= 0 && shown < (int)strlen(out)) out[shown] = 0;
}
void dialog_finish(const dialog *d, value *st) {
    bool ask;
    const dlg_line *L = st_line(d, st, &ask);
    if (!L) return;
    for (int i = (int)st_num(st, "part", 1); i >= 1 && i <= L->nparts; i++) {
        if (L->parts[i - 1].kind == DLG_EMOTE) value_set(st, "emote", value_str(L->parts[i - 1].text));
        if (L->parts[i - 1].kind == DLG_TOPIC) st_learn(st, L->parts[i - 1].text);
    }
    char buf[2048];
    plain(L, buf, sizeof buf);
    st_set(st, "part", L->nparts + 1); st_set(st, "typed", 0); st_set(st, "wait", 0); st_set(st, "shown", (double)strlen(buf));
}
int dialog_choices(const dialog *d, const value *st, char texts[][160], int max) {
    bool ask;
    const dlg_line *L = st_line(d, st, &ask);
    int n = 0;
    if (ask) {
        const char *t[64];
        int nt = topics_known(d, st, t, 64);
        for (int i = 0; i < nt && n < max; i++) snprintf(texts[n++], 160, "Tell me more about %s", t[i]);
        if (n < max) snprintf(texts[n++], 160, "Bye");
        return n;
    }
    if (!L || !L->choices) return -1;
    for (int i = 0; i < L->nchoices && n < max; i++) { const dlg_line *C = dialog_line(d, L->choices[i]); if (C) plain(C, texts[n++], 160); }
    return n;
}
static bool the_end(const dialog *d, value *st) {
    const char *t[64];
    if (topics_known(d, st, t, 64) > 0) { go_s(st, "?"); return true; }
    value_set(st, "done", value_bool(true));
    return false;
}
bool dialog_advance(const dialog *d, value *st) {
    bool ask;
    const dlg_line *L = st_line(d, st, &ask);
    int pick = (int)st_num(st, "pick", 1);
    if (ask) {
        const char *t[64];
        int nt = topics_known(d, st, t, 64);
        if (pick < 1 || pick > nt) { value_set(st, "done", value_bool(true)); return false; }   // (bye)
        char at[80]; snprintf(at, sizeof at, "#%s", t[pick - 1]);
        go_s(st, at);
        return true;
    }
    if (!L) { value_set(st, "done", value_bool(true)); return false; }
    if ((int)st_num(st, "part", 1) <= L->nparts) { dialog_finish(d, st); return true; }
    if (L->topic) { go_s(st, "?"); return true; }   // (a topic answered: back to the questions)
    int to = -1;
    const dlg_line *from = L;
    if (L->choices) {
        const dlg_line *C = pick >= 1 && pick <= L->nchoices ? dialog_line(d, L->choices[pick - 1]) : NULL;
        for (int i = 0; C && i < C->nparts; i++) if (C->parts[i].kind == DLG_TOPIC) st_learn(st, C->parts[i].text);
        to = C ? C->next : -1;
        if (C) from = C;
    } else to = L->next;
    const dlg_line *T = to >= 0 ? dialog_line(d, to) : NULL;
    if (!T) return the_end(d, st);
    if (T->row <= from->row || T->scene != L->scene) { st_set(st, "start", to); return the_end(d, st); }
    go_n(st, to);
    return true;
}
