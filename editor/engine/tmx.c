// tmx.c: Tiled's maps (.tmx, their tilesets .tsx) read as tile maps (tilemap.h: tmap_load does, by the name's ending), after Replay's
// plugins/tilemap/tmx.lua.
//
// What comes along: orthogonal maps; tile layers, in groups too, their cells as CSV, base64, zlib or gzip (not zstd), infinite maps'
// chunks; the first tileset's picture; object layers: rectangles, ellipses, points and tiles as areas, polygons as areas, polylines
// as paths, with their type and properties as props. What can't (other tilesets' tiles, a tile flipped or turned, pictures as layers,
// texts) is told in the Log.
#include "tilemap.h"
#include "image.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

// ---- XML, as much as Tiled writes: elements, their attributes (in the text itself), what's inside them ----
typedef struct xel { const char *tag; int tagn; const char *at, *at_end; const char *text, *text_end; int first, next, last; } xel;   // (first, next, last: places in xdoc.e; 0: none)
typedef struct xdoc { xel *e; int n, cap; char *src; } xdoc;
static int xml_add(xdoc *d, xel x) {
    if (d->n == d->cap) { d->cap = d->cap ? d->cap * 2 : 64; d->e = realloc(d->e, sizeof *d->e * (size_t)d->cap); }
    d->e[d->n] = x;
    return d->n++;
}
static void xml_free(xdoc *d) { free(d->e); SDL_free(d->src); memset(d, 0, sizeof *d); }
static bool xml_read(xdoc *d, char *src) {   // (takes src: SDL_LoadFile's)
    memset(d, 0, sizeof *d);
    d->src = src;
    if (!src) return false;
    xml_add(d, (xel){ 0 });               // (0: what holds all)
    int up[32] = { 0 }, deep = 0;
    for (char *p = src; (p = strchr(p, '<')); ) {
        if (!strncmp(p, "<!--", 4)) { p = strstr(p, "-->"); if (!p) break; p += 3; continue; }
        if (p[1] == '?' || p[1] == '!') { p = strchr(p, '>'); if (!p) break; continue; }
        if (p[1] == '/') { if (deep > 0) { d->e[up[deep]].text_end = p; deep--; } p++; continue; }
        xel x = { .tag = p + 1 };
        char *q = p + 1, quote = 0;
        while (*q && !strchr(" \t\r\n/>", *q)) q++;
        x.tagn = (int)(q - x.tag); x.at = q;
        while (*q && (quote || *q != '>')) { if (quote) { if (*q == quote) quote = 0; } else if (*q == '"' || *q == '\'') quote = *q; q++; }
        if (!*q) break;
        bool whole = q[-1] == '/';
        x.at_end = whole ? q - 1 : q;
        x.text = x.text_end = q + 1;
        int me = xml_add(d, x), top = up[deep];
        if (d->e[top].last) d->e[d->e[top].last].next = me; else d->e[top].first = me;
        d->e[top].last = me;
        if (!whole) { if (deep == 31) return false; up[++deep] = me; }
        p = q + 1;
    }
    return d->n > 1;
}
static bool xml_is(const xdoc *d, int i, const char *tag) { return (int)strlen(tag) == d->e[i].tagn && !strncmp(d->e[i].tag, tag, (size_t)d->e[i].tagn); }
static int xml_kid(const xdoc *d, int in, const char *tag) { for (int i = in >= 0 ? d->e[in].first : 0; i; i = d->e[i].next) if (xml_is(d, i, tag)) return i; return 0; }
static void xml_plain(const char *s, const char *end, char *out, int cap) {   // (&amp; and the like)
    static const struct { const char *e; char c; } ents[] = { { "&amp;", '&' }, { "&lt;", '<' }, { "&gt;", '>' }, { "&quot;", '"' }, { "&apos;", '\'' } };
    int n = 0;
    while (s < end && n < cap - 1) {
        char c = *s;
        int l = 1;
        for (size_t k = 0; c == '&' && k < SDL_arraysize(ents); k++) if ((size_t)(end - s) >= strlen(ents[k].e) && !strncmp(s, ents[k].e, strlen(ents[k].e))) { c = ents[k].c; l = (int)strlen(ents[k].e); break; }
        out[n++] = c;
        s += l;
    }
    out[n] = 0;
}
static bool xml_at(const xdoc *d, int i, const char *name, char *out, int cap) {   // an attribute ("": none)
    *out = 0;
    size_t n = strlen(name);
    for (const char *p = d->e[i].at; i && p < d->e[i].at_end; ) {
        while (p < d->e[i].at_end && SDL_isspace((unsigned char)*p)) p++;
        const char *a = p;
        while (p < d->e[i].at_end && *p != '=' && !SDL_isspace((unsigned char)*p)) p++;
        const char *b = p;
        while (p < d->e[i].at_end && *p != '"' && *p != '\'') p++;
        if (p >= d->e[i].at_end) return false;
        const char *v = p + 1, *e = memchr(v, *p, (size_t)(d->e[i].at_end - v));
        if (!e) return false;
        if ((size_t)(b - a) == n && !strncmp(a, name, n)) { xml_plain(v, e, out, cap); return true; }
        p = e + 1;
    }
    return false;
}
static double xml_num(const xdoc *d, int i, const char *name, double def) { char t[64]; return xml_at(d, i, name, t, sizeof t) ? SDL_strtod(t, NULL) : def; }

// ---- a layer's cells: global ids ----
static uint8_t *tmx_bytes(const char *s, const char *end, int *n) {   // base64
    uint8_t *out = malloc((size_t)(end - s) * 3 / 4 + 4);
    unsigned acc = 0;
    int bits = 0;
    *n = 0;
    for (; s < end; s++) {
        int v = *s >= 'A' && *s <= 'Z' ? *s - 'A' : *s >= 'a' && *s <= 'z' ? *s - 'a' + 26 : *s >= '0' && *s <= '9' ? *s - '0' + 52 : *s == '+' ? 62 : *s == '/' ? 63 : -1;
        if (v < 0) continue;
        acc = acc << 6 | (unsigned)v;
        if ((bits += 6) >= 8) { bits -= 8; out[(*n)++] = (uint8_t)(acc >> bits); }
    }
    return out;
}
static unsigned *tmx_gids(const xdoc *d, int data, int part, int *count) {   // (part: where the cells are: a chunk, or data itself)
    char enc[16], how[16];
    xml_at(d, data, "encoding", enc, sizeof enc); xml_at(d, data, "compression", how, sizeof how);
    const char *s = d->e[part].text, *end = d->e[part].text_end;
    unsigned *out = NULL;
    *count = 0;
    if (!strcmp(enc, "base64")) {
        int n = 0;
        uint8_t *b = tmx_bytes(s, end, &n);
        if (*how) {
            int m = 0, skip = 0;
            uint8_t *raw = NULL;
            if (!strcmp(how, "zlib")) raw = image_inflate(b, n, &m);
            else if (!strcmp(how, "gzip") && n > 18) {   // (its header: what it may have, past)
                int f = b[3];
                skip = 10;
                if (f & 4 && skip + 2 < n) skip += 2 + b[skip] + b[skip + 1] * 256;
                for (int k = 8; k <= 16; k *= 2) if (f & k) { while (skip < n && b[skip]) skip++; skip++; }
                if (f & 2) skip += 2;
                if (skip < n) raw = image_inflate_raw(b + skip, n - skip, &m);
            }
            free(b);
            if (!raw) { SDL_Log("tmx: a layer's cells (%s) can't be read: save it from Tiled as CSV, zlib or gzip", how); return NULL; }
            b = raw; n = m;
        }
        out = malloc(sizeof *out * (size_t)(n / 4 + 1));
        for (int i = 0; i + 3 < n; i += 4) out[(*count)++] = (unsigned)b[i] | (unsigned)b[i + 1] << 8 | (unsigned)b[i + 2] << 16 | (unsigned)b[i + 3] << 24;
        free(b);
    } else if (!strcmp(enc, "csv")) {
        out = malloc(sizeof *out * (size_t)(end - s + 1));
        for (; s < end; ) {
            if (*s < '0' || *s > '9') { s++; continue; }
            unsigned v = 0;
            while (s < end && *s >= '0' && *s <= '9') v = v * 10 + (unsigned)(*s++ - '0');
            out[(*count)++] = v;
        }
    } else {                              // (the old way: a <tile gid="..."/> each)
        int n = 0;
        for (int i = d->e[part].first; i; i = d->e[i].next) n++;
        out = malloc(sizeof *out * (size_t)(n + 1));
        for (int i = d->e[part].first; i; i = d->e[i].next) out[(*count)++] = (unsigned)xml_num(d, i, "gid", 0);
    }
    return out;
}

typedef struct tmx { xdoc d; tmap *m; int ox, oy, flipped, dropped, more; unsigned first, last; } tmx;
static int tmx_cell(tmx *t, unsigned gid) {
    if (!gid) return TMAP_NONE;
    unsigned id = gid & 0x0fffffffu;      // (the top bits: flipped, turned)
    if (id != gid) t->flipped++;
    if (id < t->first || id >= t->last || id - t->first >= 65535) { t->dropped++; return TMAP_NONE; }
    return (int)(id - t->first);
}
static void tmx_props(const tmx *t, int o, int tile, const char *shape, char *out, int cap) {   // its type and its properties, as JSON5
    const xdoc *d = &t->d;
    value v = value_obj();
    char name[64], type[64], text[200];
    if (xml_at(d, o, "type", text, sizeof text) || xml_at(d, o, "class", text, sizeof text)) if (*text) value_set(&v, "type", value_str(text));
    for (int p = d->e[xml_kid(d, o, "properties")].first; p && xml_kid(d, o, "properties"); p = d->e[p].next) {
        if (!xml_is(d, p, "property") || !xml_at(d, p, "name", name, sizeof name)) continue;
        xml_at(d, p, "type", type, sizeof type);
        if (!xml_at(d, p, "value", text, sizeof text)) xml_plain(d->e[p].text, d->e[p].text_end, text, sizeof text);
        value_set(&v, name, !strcmp(type, "int") || !strcmp(type, "float") ? value_num(SDL_strtod(text, NULL)) : !strcmp(type, "bool") ? value_bool(!strcmp(text, "true")) : value_str(text));
    }
    if (tile >= 0) value_set(&v, "tile", value_num(tile));
    if (shape) value_set(&v, "shape", value_str(shape));
    *out = 0;
    if (v.count) {
        char *s = value_write(&v);
        if ((int)strlen(s) < cap) SDL_strlcpy(out, s, (size_t)cap); else SDL_Log("tmx: an object's properties are longer than %d letters: not kept", cap - 1);
        free(s);
    }
    value_free(&v);
}
static void tmx_objects(tmx *t, int group) {
    const xdoc *d = &t->d;
    double ox = xml_num(d, group, "offsetx", 0) - t->ox * (double)t->m->tile, oy = xml_num(d, group, "offsety", 0) - t->oy * (double)t->m->tile;
    for (int o = d->e[group].first; o; o = d->e[o].next) {
        if (!xml_is(d, o, "object")) continue;
        tmap_shape s = { 0 };
        s.x = xml_num(d, o, "x", 0) + ox; s.y = xml_num(d, o, "y", 0) + oy; s.w = xml_num(d, o, "width", 0); s.h = xml_num(d, o, "height", 0);
        if (!xml_at(d, o, "name", s.name, sizeof s.name) || !s.name[0]) if (!xml_at(d, o, "type", s.name, sizeof s.name) || !s.name[0]) SDL_snprintf(s.name, sizeof s.name, "object %.0f", xml_num(d, o, "id", 0));
        if (xml_num(d, o, "rotation", 0) != 0) SDL_Log("tmx: %s: turned in Tiled, not here", s.name);
        if (xml_kid(d, o, "text")) { SDL_Log("tmx: %s: a text, left out", s.name); continue; }
        int poly = xml_kid(d, o, "polygon"), line = xml_kid(d, o, "polyline"), tile = TMAP_NONE;
        if (poly || line) {
            const char *p = d->e[poly ? poly : line].at, *end = d->e[poly ? poly : line].at_end;
            double *pts = NULL;
            int n = 0, cap = 0;
            for (p = SDL_strnstr(p, "points=", (size_t)(end - p)), p = p ? p + 8 : end; p < end && *p != '"' && *p != '\''; ) {
                char *q;
                double x = SDL_strtod(p, &q);
                if (q == p || *q != ',') break;
                p = q + 1;
                double y = SDL_strtod(p, &q);
                if (q == p) break;
                for (p = q; p < end && *p == ' '; p++) {}
                if (n + 2 > cap) { cap = cap ? cap * 2 : 32; pts = realloc(pts, sizeof *pts * (size_t)cap); }
                pts[n++] = s.x + x; pts[n++] = s.y + y;
            }
            tmx_props(t, o, -1, NULL, s.props, sizeof s.props);
            if (n >= (poly ? 6 : 4)) { s.x = s.y = s.w = s.h = 0; s.pts = pts; s.n = n / 2; tmap_shape_add(t->m, line != 0, &s); }
            free(pts);
            continue;
        }
        unsigned gid = (unsigned)xml_num(d, o, "gid", 0);
        if (gid) { s.y -= s.h; tile = tmx_cell(t, gid); }   // (a tile placed: its y is its foot)
        tmx_props(t, o, tile, xml_kid(d, o, "ellipse") ? "ellipse" : xml_kid(d, o, "point") ? "point" : NULL, s.props, sizeof s.props);
        tmap_shape_add(t->m, false, &s);
    }
}
static void tmx_walk(tmx *t, int in, const char *before, bool shown) {
    const xdoc *d = &t->d;
    for (int i = d->e[in].first; i; i = d->e[i].next) {
        char name[64], full[140];
        if (!xml_at(d, i, "name", name, sizeof name)) SDL_snprintf(name, sizeof name, "layer %d", t->m->nlayers + 1);
        SDL_snprintf(full, sizeof full, "%s%s", before, name);
        bool on = shown && xml_num(d, i, "visible", 1) != 0;
        if (xml_is(d, i, "group")) { SDL_strlcat(full, "/", sizeof full); tmx_walk(t, i, full, on); }
        else if (xml_is(d, i, "objectgroup")) tmx_objects(t, i);
        else if (xml_is(d, i, "imagelayer")) SDL_Log("tmx: %s: a picture as a layer, left out", full);
        else if (xml_is(d, i, "layer")) {
            int L = tmap_add_layer(t->m, full), data = xml_kid(d, i, "data");
            if (L < 0) { t->more++; continue; }
            t->m->layers[L].visible = on;
            bool chunks = xml_kid(d, data, "chunk") != 0;
            for (int c = data && chunks ? xml_kid(d, data, "chunk") : data; c; c = chunks ? d->e[c].next : 0) {
                int n = 0, x0 = chunks ? (int)xml_num(d, c, "x", 0) - t->ox : 0, y0 = chunks ? (int)xml_num(d, c, "y", 0) - t->oy : 0, w = chunks ? (int)xml_num(d, c, "width", 16) : (int)xml_num(d, i, "width", t->m->w);
                unsigned *g = tmx_gids(d, data, c, &n);
                for (int k = 0; g && w > 0 && k < n; k++) if (x0 + k % w >= 0 && y0 + k / w >= 0) tmap_set(t->m, L, x0 + k % w, y0 + k / w, tmx_cell(t, g[k]));
                free(g);
            }
        }
    }
}
static void tmx_bounds(const xdoc *d, int in, int b[4]) {   // (an infinite map's: of its chunks)
    for (int i = d->e[in].first; i; i = d->e[i].next) {
        if (xml_is(d, i, "group")) tmx_bounds(d, i, b);
        if (!xml_is(d, i, "layer")) continue;
        for (int c = d->e[xml_kid(d, i, "data")].first; c && xml_kid(d, i, "data"); c = d->e[c].next) {
            int x = (int)xml_num(d, c, "x", 0), y = (int)xml_num(d, c, "y", 0);
            b[0] = SDL_min(b[0], x); b[1] = SDL_min(b[1], y);
            b[2] = SDL_max(b[2], x + (int)xml_num(d, c, "width", 0)); b[3] = SDL_max(b[3], y + (int)xml_num(d, c, "height", 0));
        }
    }
}
static void tmx_dir(const char *path, char *out, int cap) { SDL_strlcpy(out, path, (size_t)cap); char *a = strrchr(out, '/'), *b = strrchr(out, '\\'); if (b > a) a = b; if (a) a[1] = 0; else *out = 0; }

bool tmx_load(tmap *m, const char *path, char *err, int errcap) {
    tmx t = { .m = m, .first = 1, .last = 0x10000000u };
    size_t len;
    char *text = SDL_LoadFile(path, &len);
    int map = xml_read(&t.d, text) ? xml_kid(&t.d, 0, "map") : 0;
    tmap_free(m);
    if (!map) {
        if (err) SDL_snprintf(err, (size_t)errcap, "%s", text ? "not a Tiled map" : SDL_GetError());
        xml_free(&t.d);
        tmap_init(m, 32, 20);
        return false;
    }
    const xdoc *d = &t.d;
    char word[512], dir[1100], file[1700], picture[512] = "", sub[512] = "";
    int w = (int)xml_num(d, map, "width", 1), h = (int)xml_num(d, map, "height", 1), tile = (int)xml_num(d, map, "tilewidth", 16);
    if (xml_at(d, map, "orientation", word, sizeof word) && strcmp(word, "orthogonal")) SDL_Log("tmx: an %s map, drawn as an orthogonal one", word);
    if (tile != (int)xml_num(d, map, "tileheight", 16)) SDL_Log("tmx: tiles of %d x %.0f: square ones here", tile, xml_num(d, map, "tileheight", 16));
    if (xml_num(d, map, "infinite", 0) != 0) {
        int b[4] = { 1 << 30, 1 << 30, -(1 << 30), -(1 << 30) };
        tmx_bounds(d, map, b);
        if (b[2] > b[0]) { t.ox = b[0]; t.oy = b[1]; w = b[2] - b[0]; h = b[3] - b[1]; }
    }
    if (w > TMAP_MAX || h > TMAP_MAX) SDL_Log("tmx: %d x %d cells: cut at %d", w, h, TMAP_MAX);
    // the tilesets: the first one's picture; where the next one's tiles start
    int sets = 0, set = 0;
    for (int i = d->e[map].first; i; i = d->e[i].next) if (xml_is(d, i, "tileset")) {
        unsigned g = (unsigned)xml_num(d, i, "firstgid", 1);
        if (!sets++) { set = i; t.first = g; }
        else if (g < t.first) { t.last = t.first; t.first = g; set = i; }
        else if (g < t.last) t.last = g;
    }
    xdoc ts = { 0 };
    const xdoc *sd = d;
    int se = set;
    if (set && xml_at(d, set, "source", word, sizeof word)) {
        tmx_dir(path, dir, sizeof dir);
        SDL_snprintf(file, sizeof file, "%s%s", dir, word);
        tmx_dir(word, sub, sizeof sub);
        if (xml_read(&ts, SDL_LoadFile(file, &len)) && (se = xml_kid(&ts, 0, "tileset"))) sd = &ts;
        else { SDL_Log("tmx: its tileset can't be read: %s", file); se = 0; }
    }
    if (se) {
        int im = xml_kid(sd, se, "image");
        if (im && xml_at(sd, im, "source", word, sizeof word)) SDL_snprintf(picture, sizeof picture, "%s%s", sub, word);
        else SDL_Log("tmx: its tileset is a picture a tile, not one of all: tiles.png instead");
        if (xml_num(sd, se, "margin", 0) + xml_num(sd, se, "spacing", 0) > 0) SDL_Log("tmx: its tileset has gaps between its tiles: here they're taken edge to edge");
    }
    xml_free(&ts);
    tmap_init(m, w, h);
    m->tile = SDL_clamp(tile, 1, 512);
    if (*picture) { for (char *c = picture; *c; c++) if (*c == '\\') *c = '/'; SDL_strlcpy(m->tileset, picture, sizeof m->tileset); }
    free(m->layers[0].cells);             // (a new map's own layer: not Tiled's)
    memset(&m->layers[0], 0, sizeof m->layers[0]);
    m->nlayers = 0;
    tmx_walk(&t, map, "", true);
    if (!m->nlayers) tmap_add_layer(m, "ground");
    if (t.dropped) SDL_Log("tmx: %d cells of other tilesets left out (a map has one here)", t.dropped);
    if (t.flipped) SDL_Log("tmx: %d tiles flipped or turned: drawn as they are in the tileset", t.flipped);
    if (t.more) SDL_Log("tmx: %d layers more than the %d a map may have: left out", t.more, TMAP_LAYERS);
    xml_free(&t.d);
    return true;
}
