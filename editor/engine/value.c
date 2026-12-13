// value.c: dynamic values and JSON5 (see value.h)
#include "value.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *dup(const char *s) {
    size_t n = strlen(s) + 1;
    char *d = malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

value value_null(void) { return (value){ .kind = V_NULL }; }
value value_bool(bool b) { return (value){ .kind = V_BOOL, .b = b }; }
value value_num(double n) { return (value){ .kind = V_NUM, .n = n }; }
value value_str(const char *s) { return (value){ .kind = V_STR, .s = dup(s ? s : "") }; }
value value_list(void) { return (value){ .kind = V_LIST }; }
value value_obj(void) { return (value){ .kind = V_OBJ }; }

void value_free(value *v) {
    if (!v) return;
    if (v->kind == V_STR) free(v->s);
    if (v->kind == V_LIST || v->kind == V_OBJ) {
        for (int i = 0; i < v->count; i++) {
            value_free(&v->items[i]);
            if (v->keys) free(v->keys[i]);
        }
        free(v->items);
        free(v->keys);
    }
    *v = value_null();
}

value value_copy(const value *v) {
    value c = *v;
    if (v->kind == V_STR) c.s = dup(v->s);
    if (v->kind == V_LIST || v->kind == V_OBJ) {
        c.items = v->count ? malloc(sizeof(value) * v->count) : NULL;
        c.keys = v->kind == V_OBJ && v->count ? malloc(sizeof(char *) * v->count) : NULL;
        c.cap = v->count;
        for (int i = 0; i < v->count; i++) {
            c.items[i] = value_copy(&v->items[i]);
            if (c.keys) c.keys[i] = dup(v->keys[i]);
        }
    }
    return c;
}

bool value_equal(const value *a, const value *b) {
    if (a->kind != b->kind) return false;
    switch (a->kind) {
    case V_NULL: return true;
    case V_BOOL: return a->b == b->b;
    case V_NUM: return a->n == b->n || (a->n != a->n && b->n != b->n);
    case V_STR: return !strcmp(a->s, b->s);
    default:
        if (a->count != b->count) return false;
        for (int i = 0; i < a->count; i++) {
            if (a->kind == V_OBJ && strcmp(a->keys[i], b->keys[i])) return false;
            if (!value_equal(&a->items[i], &b->items[i])) return false;
        }
        return true;
    }
}

static bool value__grow(value *v) {
    if (v->count < v->cap) return true;
    int cap = v->cap ? v->cap * 2 : 4;
    value *items = realloc(v->items, sizeof(value) * cap);
    if (!items) return false;
    v->items = items;
    if (v->kind == V_OBJ) {
        char **keys = realloc(v->keys, sizeof(char *) * cap);
        if (!keys) return false;
        v->keys = keys;
    }
    v->cap = cap;
    return true;
}

value *value_push(value *list, value item) {
    if (list->kind != V_LIST || !value__grow(list)) { value_free(&item); return NULL; }
    list->items[list->count] = item;
    return &list->items[list->count++];
}

value *value_insert(value *list, int at, value item) {
    if (list->kind != V_LIST || !value__grow(list)) { value_free(&item); return NULL; }
    if (at < 0 || at > list->count) at = list->count;
    memmove(list->items + at + 1, list->items + at, sizeof *list->items * (size_t)(list->count - at));
    list->items[at] = item;
    list->count++;
    return &list->items[at];
}

value value_take(value *v, int at) {
    value out = value_null();
    if ((v->kind != V_LIST && v->kind != V_OBJ) || at < 0 || at >= v->count) return out;
    out = v->items[at];
    if (v->kind == V_OBJ) {
        free(v->keys[at]);
        memmove(v->keys + at, v->keys + at + 1, sizeof *v->keys * (size_t)(v->count - at - 1));
    }
    memmove(v->items + at, v->items + at + 1, sizeof *v->items * (size_t)(v->count - at - 1));
    v->count--;
    return out;
}

void value_del(value *obj, const char *key) {
    for (int i = 0; obj->kind == V_OBJ && i < obj->count; i++)
        if (!strcmp(obj->keys[i], key)) { value t = value_take(obj, i); value_free(&t); return; }
}

value *value_get(const value *obj, const char *key) {
    if (obj->kind != V_OBJ) return NULL;
    for (int i = 0; i < obj->count; i++) if (!strcmp(obj->keys[i], key)) return &obj->items[i];
    return NULL;
}

value *value_set(value *obj, const char *key, value item) {
    value *had = value_get(obj, key);
    if (had) { value_free(had); *had = item; return had; }
    if (obj->kind != V_OBJ || !value__grow(obj)) { value_free(&item); return NULL; }
    obj->keys[obj->count] = dup(key);
    obj->items[obj->count] = item;
    return &obj->items[obj->count++];
}

// ---- reading ---------------------------------------------------------------------------------------------

typedef struct reader { const char *p, *start; char *err; size_t errcap; bool failed; } reader;

static int line_of(reader *r) {
    int n = 1;
    for (const char *q = r->start; q < r->p; q++) n += *q == '\n';
    return n;
}
static void value__fail(reader *r, const char *what) {
    if (!r->failed && r->err && r->errcap) snprintf(r->err, r->errcap, "%d: %s", line_of(r), what);
    r->failed = true;
}

static void skip(reader *r) {
    for (;;) {
        while (*r->p && isspace((unsigned char)*r->p)) r->p++;
        if (r->p[0] == '/' && r->p[1] == '/') { while (*r->p && *r->p != '\n') r->p++; continue; }
        if (r->p[0] == '/' && r->p[1] == '*') {
            const char *e = strstr(r->p + 2, "*/");
            if (!e) { value__fail(r, "a comment that doesn't end"); r->p += strlen(r->p); return; }
            r->p = e + 2;
            continue;
        }
        return;
    }
}

// a growing buffer for strings
typedef struct sbuf { char *s; size_t n, cap; } sbuf;
static void sb_put(sbuf *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t cap = (b->n + n + 1) * 2;
        char *t = realloc(b->s, cap);
        if (!t) return;
        b->s = t; b->cap = cap;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}
static void sb_utf8(sbuf *b, unsigned c) {
    char u[4]; int n;
    if (c < 0x80) { u[0] = (char)c; n = 1; }
    else if (c < 0x800) { u[0] = (char)(0xC0 | c >> 6); u[1] = (char)(0x80 | (c & 63)); n = 2; }
    else if (c < 0x10000) { u[0] = (char)(0xE0 | c >> 12); u[1] = (char)(0x80 | (c >> 6 & 63)); u[2] = (char)(0x80 | (c & 63)); n = 3; }
    else { u[0] = (char)(0xF0 | c >> 18); u[1] = (char)(0x80 | (c >> 12 & 63)); u[2] = (char)(0x80 | (c >> 6 & 63)); u[3] = (char)(0x80 | (c & 63)); n = 4; }
    sb_put(b, u, n);
}
static unsigned hex4(reader *r) {
    unsigned c = 0;
    for (int i = 0; i < 4; i++) {
        char h = *r->p;
        if (!isxdigit((unsigned char)h)) { value__fail(r, "\\u needs four hex digits"); return 0; }
        c = c * 16 + (unsigned)(isdigit((unsigned char)h) ? h - '0' : (tolower((unsigned char)h) - 'a' + 10));
        r->p++;
    }
    return c;
}

static char *read_string(reader *r) {
    char q = *r->p++;
    sbuf b = { 0 };
    sb_put(&b, "", 0);
    while (*r->p && *r->p != q) {
        if (*r->p == '\n') { value__fail(r, "a string that doesn't end on its line"); break; }
        if (*r->p != '\\') { const char *s = r->p; while (*r->p && *r->p != q && *r->p != '\\' && *r->p != '\n') r->p++; sb_put(&b, s, (size_t)(r->p - s)); continue; }
        r->p++;
        char e = *r->p++;
        switch (e) {
        case 'n': sb_put(&b, "\n", 1); break;
        case 't': sb_put(&b, "\t", 1); break;
        case 'r': sb_put(&b, "\r", 1); break;
        case 'b': sb_put(&b, "\b", 1); break;
        case 'f': sb_put(&b, "\f", 1); break;
        case 'v': sb_put(&b, "\v", 1); break;
        case '0': sb_put(&b, "", 0); break;
        case '\r': if (*r->p == '\n') r->p++; break;   // a line continued
        case '\n': break;
        case 'u': {
            unsigned c = hex4(r);
            if (c >= 0xD800 && c < 0xDC00 && r->p[0] == '\\' && r->p[1] == 'u') {
                r->p += 2;
                unsigned lo = hex4(r);
                c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
            }
            sb_utf8(&b, c);
            break;
        }
        case 'x': {
            unsigned c = 0;
            for (int i = 0; i < 2 && isxdigit((unsigned char)*r->p); i++, r->p++)
                c = c * 16 + (unsigned)(isdigit((unsigned char)*r->p) ? *r->p - '0' : tolower((unsigned char)*r->p) - 'a' + 10);
            sb_utf8(&b, c);
            break;
        }
        case 0: value__fail(r, "a string that doesn't end"); r->p--; break;
        default: sb_put(&b, &e, 1); break;
        }
    }
    if (*r->p == q) r->p++;
    else value__fail(r, "a string that doesn't end");
    return b.s;
}

static bool ident_start(char c) { return isalpha((unsigned char)c) || c == '_' || c == '$' || (unsigned char)c >= 0x80; }
static bool ident_char(char c) { return ident_start(c) || isdigit((unsigned char)c); }

static value read_value(reader *r, int depth);

static value read_number(reader *r) {
    const char *s = r->p;
    double sign = 1;
    if (*r->p == '+' || *r->p == '-') { sign = *r->p == '-' ? -1 : 1; r->p++; }
    if (!strncmp(r->p, "Infinity", 8)) { r->p += 8; return value_num(sign * INFINITY); }
    if (!strncmp(r->p, "NaN", 3)) { r->p += 3; return value_num(NAN); }
    if (r->p[0] == '0' && (r->p[1] == 'x' || r->p[1] == 'X')) {
        char *e;
        unsigned long long h = strtoull(r->p + 2, &e, 16);
        if (e == r->p + 2) { value__fail(r, "a hex number without digits"); return value_null(); }
        r->p = e;
        return value_num(sign * (double)h);
    }
    char *e;
    double d = strtod(r->p, &e);
    if (e == r->p) { r->p = s; value__fail(r, "a value expected"); return value_null(); }
    r->p = e;
    return value_num(sign * d);
}

static value read_value(reader *r, int depth) {
    skip(r);
    if (depth > 64) { value__fail(r, "nested more than 64 deep"); return value_null(); }
    char c = *r->p;
    if (c == '{' || c == '[') {
        bool obj = c == '{';
        char close = obj ? '}' : ']';
        value v = obj ? value_obj() : value_list();
        r->p++;
        for (;;) {
            skip(r);
            if (*r->p == close) { r->p++; return v; }
            if (!*r->p || r->failed) { value__fail(r, obj ? "'}' expected" : "']' expected"); return v; }
            if (obj) {
                char *key;
                if (*r->p == '"' || *r->p == '\'') key = read_string(r);
                else if (ident_start(*r->p)) {
                    const char *s = r->p;
                    while (ident_char(*r->p)) r->p++;
                    key = malloc((size_t)(r->p - s) + 1);
                    memcpy(key, s, (size_t)(r->p - s)); key[r->p - s] = 0;
                } else { value__fail(r, "a key expected"); return v; }
                skip(r);
                if (*r->p != ':') { free(key); value__fail(r, "':' expected"); return v; }
                r->p++;
                value item = read_value(r, depth + 1);
                value_set(&v, key, item);
                free(key);
            } else {
                value_push(&v, read_value(r, depth + 1));
            }
            if (r->failed) return v;
            skip(r);
            if (*r->p == ',') { r->p++; continue; }
            if (*r->p != close) { value__fail(r, obj ? "',' or '}' expected" : "',' or ']' expected"); return v; }
        }
    }
    if (c == '"' || c == '\'') { char *s = read_string(r); value v = { .kind = V_STR, .s = s }; return v; }
    if (!strncmp(r->p, "true", 4) && !ident_char(r->p[4])) { r->p += 4; return value_bool(true); }
    if (!strncmp(r->p, "false", 5) && !ident_char(r->p[5])) { r->p += 5; return value_bool(false); }
    if (!strncmp(r->p, "null", 4) && !ident_char(r->p[4])) { r->p += 4; return value_null(); }
    if (c == '-' || c == '+' || c == '.' || isdigit((unsigned char)c) || c == 'I' || c == 'N') return read_number(r);
    value__fail(r, c ? "a value expected" : "a value expected, the text ended");
    return value_null();
}

bool value_parse(const char *text, value *out, char *err, size_t errcap) {
    reader r = { text ? text : "", text ? text : "", err, errcap, false };
    if (err && errcap) err[0] = 0;
    if (r.p[0] == '\xEF' && r.p[1] == '\xBB' && r.p[2] == '\xBF') r.p += 3;   // UTF-8 BOM
    value v = read_value(&r, 0);
    skip(&r);
    if (!r.failed && *r.p) value__fail(&r, "more after the value");
    if (r.failed) { value_free(&v); *out = value_null(); return false; }
    *out = v;
    return true;
}

// ---- writing ---------------------------------------------------------------------------------------------

static void value__put_number(sbuf *b, double n) {
    char t[40];
    if (n != n) { sb_put(b, "NaN", 3); return; }
    if (isinf(n)) { sb_put(b, n < 0 ? "-Infinity" : "Infinity", n < 0 ? 9 : 8); return; }
    if (n == floor(n) && fabs(n) < 9007199254740992.0) snprintf(t, sizeof t, "%.0f", n == 0 ? 0.0 : n);
    else {
        for (int p = 15; p <= 17; p++) {
            snprintf(t, sizeof t, "%.*g", p, n);
            if (strtod(t, NULL) == n) break;
        }
    }
    sb_put(b, t, strlen(t));
}

static void put_string(sbuf *b, const char *s) {
    sb_put(b, "\"", 1);
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        char t[8];
        if (c == '"') sb_put(b, "\\\"", 2);
        else if (c == '\\') sb_put(b, "\\\\", 2);
        else if (c == '\n') sb_put(b, "\\n", 2);
        else if (c == '\r') sb_put(b, "\\r", 2);
        else if (c == '\t') sb_put(b, "\\t", 2);
        else if (c < 0x20 || c == 0x7f) { snprintf(t, sizeof t, "\\u%04x", c); sb_put(b, t, 6); }
        else sb_put(b, (const char *)&c, 1);
    }
    sb_put(b, "\"", 1);
}

static void put_key(sbuf *b, const char *k) {
    bool plain = ident_start(*k) && (unsigned char)*k < 0x80;
    for (const char *q = k; plain && *q; q++) plain = ident_char(*q) && (unsigned char)*q < 0x80;
    if (plain && strcmp(k, "true") && strcmp(k, "false") && strcmp(k, "null")) sb_put(b, k, strlen(k));
    else put_string(b, k);
}

enum { LINE = 100 };                      // an object or list goes on one line when it fits in this

static void put_value(sbuf *b, const value *v, int indent, bool inline_only);

static bool fits_inline(const value *v, int room) {
    sbuf t = { 0 };
    put_value(&t, v, 0, true);
    bool ok = t.s && !strchr(t.s, '\n') && (int)t.n <= room;
    free(t.s);
    return ok;
}

static void put_value(sbuf *b, const value *v, int indent, bool inline_only) {
    switch (v->kind) {
    case V_NULL: sb_put(b, "null", 4); return;
    case V_BOOL: sb_put(b, v->b ? "true" : "false", v->b ? 4 : 5); return;
    case V_NUM: value__put_number(b, v->n); return;
    case V_STR: put_string(b, v->s); return;
    default: break;
    }
    bool obj = v->kind == V_OBJ;
    if (!v->count) { sb_put(b, obj ? "{}" : "[]", 2); return; }
    if (inline_only || fits_inline(v, LINE - indent)) {
        sb_put(b, obj ? "{ " : "[", obj ? 2 : 1);
        for (int i = 0; i < v->count; i++) {
            if (i) sb_put(b, ", ", 2);
            if (obj) { put_key(b, v->keys[i]); sb_put(b, ": ", 2); }
            put_value(b, &v->items[i], indent, true);
        }
        sb_put(b, obj ? " }" : "]", obj ? 2 : 1);
        return;
    }
    sb_put(b, obj ? "{\n" : "[\n", 2);
    for (int i = 0; i < v->count; i++) {
        for (int k = 0; k < indent + 2; k++) sb_put(b, " ", 1);
        if (obj) { put_key(b, v->keys[i]); sb_put(b, ": ", 2); }
        put_value(b, &v->items[i], indent + 2, false);
        sb_put(b, ",\n", 2);
    }
    for (int k = 0; k < indent; k++) sb_put(b, " ", 1);
    sb_put(b, obj ? "}" : "]", 1);
}

char *value_write(const value *v) {
    sbuf b = { 0 };
    put_value(&b, v, 0, false);
    sb_put(&b, "\n", 1);
    return b.s;
}

// ---- a file's text patched: its comments and layout kept --------------------------------------------------

static const char *vp__ws(const char *p) {   // whitespace and comments skipped
    for (;;) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (p[0] == '/' && p[1] == '/') { while (*p && *p != '\n') p++; continue; }
        if (p[0] == '/' && p[1] == '*') { const char *e = strstr(p + 2, "*/"); p = e ? e + 2 : p + strlen(p); continue; }
        return p;
    }
}
static const char *vp__str(const char *p) {  // past a ' or " string
    char q = *p++;
    while (*p && *p != q) { if (*p == '\\' && p[1]) p++; p++; }
    return *p ? p + 1 : p;
}
static const char *vp__value(const char *p) {   // past a value (its text: brackets, strings and comments heeded)
    if (*p == '"' || *p == '\'') return vp__str(p);
    if (*p == '{' || *p == '[') {
        int depth = 0;
        while (*p) {
            if (*p == '"' || *p == '\'') { p = vp__str(p); continue; }
            if (p[0] == '/' && (p[1] == '/' || p[1] == '*')) { p = vp__ws(p); continue; }
            if (*p == '{' || *p == '[') depth++;
            else if (*p == '}' || *p == ']') { if (--depth == 0) return p + 1; }
            p++;
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n' && !(p[0] == '/' && (p[1] == '/' || p[1] == '*'))) p++;
    return p;
}

char *value_patch(const char *old_text, const value *now) {
    if (!old_text || !now) return NULL;
    value was;
    if (!value_parse(old_text, &was, NULL, 0)) return NULL;
    char *out = NULL;
    if (value_equal(&was, now)) { out = malloc(strlen(old_text) + 1); if (out) strcpy(out, old_text); value_free(&was); return out; }
    bool fits = was.kind == V_OBJ && now->kind == V_OBJ && was.count == now->count;
    for (int i = 0; fits && i < now->count; i++) fits = !strcmp(was.keys[i], now->keys[i]);   // (the same keys, in order: only values moved)
    value_free(&was);
    if (!fits) return NULL;
    size_t cap = strlen(old_text) + 256, len = 0;
    out = malloc(cap);
    if (!out) return NULL;
    const char *p = vp__ws(old_text), *from = old_text;
    if (*p != '{') { free(out); return NULL; }
    p = vp__ws(p + 1);
    for (int i = 0; i < now->count; i++) {
        const char *ks = p;
        if (*p == '"' || *p == '\'') p = vp__str(p);
        else while (*p && *p != ':' && *p != ' ' && *p != '\t') p++;
        p = vp__ws(p);
        if (*p != ':') { free(out); return NULL; }
        const char *vs = vp__ws(p + 1), *ve = vp__value(vs);
        const char *ls = ks;              // (the key's line's indent: the new value's lines after its first)
        while (ls > old_text && ls[-1] != '\n') ls--;
        int indent = (int)(ks - ls);
        value item;
        char tmp[64];
        size_t vlen = (size_t)(ve - vs);
        char *was_text = malloc(vlen + 1);
        if (!was_text) { free(out); return NULL; }
        memcpy(was_text, vs, vlen); was_text[vlen] = 0;
        bool same = value_parse(was_text, &item, NULL, 0) && value_equal(&item, &now->items[i]);
        value_free(&item);
        free(was_text);
        (void)tmp;
        if (!same) {
            char *t = value_write(&now->items[i]);
            if (!t) { free(out); return NULL; }
            size_t tl = strlen(t);
            while (tl && t[tl - 1] == '\n') t[--tl] = 0;
            size_t need = len + (size_t)(vs - from) + tl * (size_t)(indent + 2) + (size_t)strlen(ve) + 16;
            if (need > cap) { cap = need * 2; char *o2 = realloc(out, cap); if (!o2) { free(t); free(out); return NULL; } out = o2; }
            memcpy(out + len, from, (size_t)(vs - from)); len += (size_t)(vs - from);
            for (const char *c = t; *c; c++) {
                out[len++] = *c;
                if (*c == '\n') for (int k = 0; k < indent; k++) out[len++] = ' ';
            }
            free(t);
            from = ve;
        }
        p = vp__ws(ve);
        if (*p == ',') p = vp__ws(p + 1);
    }
    size_t rest = strlen(from);
    if (len + rest + 1 > cap) { cap = len + rest + 1; char *o2 = realloc(out, cap); if (!o2) { free(out); return NULL; } out = o2; }
    memcpy(out + len, from, rest + 1);
    value check;                          // (it reads back as the value, or the canonical text instead)
    bool ok = value_parse(out, &check, NULL, 0) && value_equal(&check, now);
    value_free(&check);
    if (!ok) { free(out); return NULL; }
    return out;
}
