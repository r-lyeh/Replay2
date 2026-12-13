// soundgraph.c: sound graphs (soundgraph.h). Replay's runtime/soundgraph.lua, kind for kind: the same arithmetic in
// the same order (doubles), so the same samples.
#include "soundgraph.h"
#include "rmath.h"      // (sin, exp, pow...: the same bits everywhere, as Replay's Lua run with them)
#include "value.h"
#include "sfxr.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const double TAU = 6.283185307179586, PI_ = 3.141592653589793;
static const char *const soundgraph__WAVES[] = { "sine", "square", "saw", "triangle" };
static const char *const COLORS[] = { "white", "pink", "brown" };
static const char *const FILTERS[] = { "lowpass", "highpass", "bandpass", "notch", "peak", "lowshelf", "highshelf" };
static const char *const LOOPS[] = { "once", "loop" };

#define OPT(nm, arr, n) { nm, 1, n, 1, NULL, n, arr }
#define NUM(nm, a, b, d) { nm, a, b, d, NULL }
#define NUMU(nm, a, b, d, u) { nm, a, b, d, u }
#define LOG(nm, a, b, d) { nm, a, b, d, NULL, 0, NULL, true }
#define LOGU(nm, a, b, d, u) { nm, a, b, d, u, 0, NULL, true }
#define INT(nm, a, b, d) { nm, a, b, d, NULL, 0, NULL, false, true }
#define FILE_(nm) { nm, 0, 0, 0, NULL, 0, NULL, false, false, true }
#define A(nm) { nm, false, 0 }
#define C(nm, d) { nm, true, d }

static const sg_kind soundgraph__KINDS[] = {
    { "output", "Output", "what you hear: its length and loudness", 0x8a2b2b, 1, { A("in") }, false, false, 2,
      { LOGU("length", 0.05, SG_MAX_LENGTH, 0.6, "s"), NUM("volume", 0, 1, 0.8) } },
    { "osc", "Oscillator", "a tone: pitch (octaves) and amp wired move it", 0x3c3c83, 2, { C("pitch", 0), C("amp", 1) }, true, false, 4,
      { OPT("wave", soundgraph__WAVES, 4), LOGU("freq", 20, 8000, 440, "Hz"), NUM("duty", 0.05, 0.95, 0.5), NUM("level", 0, 1, 0.8) } },
    { "noise", "Noise", "hiss: white, pink (softer) or brown (a rumble)", 0x3c3c83, 1, { C("amp", 1) }, true, false, 3,
      { OPT("color", COLORS, 3), NUM("level", 0, 1, 0.8), INT("seed", 1, 999, 1) } },
    { "env", "Envelope", "attack, decay, sustain, release: 0..1 over time (wire it into an amp)", 0x6a5a20, 0, { { 0 } }, true, true, 5,
      { NUMU("attack", 0, 2, 0.01, "s"), NUMU("decay", 0, 2, 0.15, "s"), NUM("sustain", 0, 1, 0.5), NUMU("hold", 0, 5, 0.2, "s"), NUMU("release", 0, 3, 0.25, "s") } },
    { "slide", "Slide", "from one value to another (octaves, for a pitch)", 0x6a5a20, 0, { { 0 } }, true, true, 4,
      { NUM("from", -4, 4, 1), NUM("to", -4, 4, -1), LOGU("time", 0.01, 5, 0.3, "s"), NUM("curve", -1, 1, 0) } },
    { "lfo", "LFO", "a slow wave: vibrato (into pitch), tremolo (into amp), wah (into cutoff)", 0x6a5a20, 0, { { 0 } }, true, true, 4,
      { OPT("wave", soundgraph__WAVES, 4), LOGU("rate", 0.1, 40, 6, "Hz"), NUM("depth", 0, 2, 0.1), NUM("offset", -2, 2, 0) } },
    { "number", "Value", "a constant", 0x6a5a20, 0, { { 0 } }, true, true, 1, { NUM("value", -4, 4, 1) } },
    { "gain", "Gain", "louder or softer; amount wired (an envelope) shapes it", 0x2e5470, 2, { A("in"), C("amount", 1) }, true, false, 1,
      { NUM("gain", 0, 4, 1) } },
    { "mix", "Mix", "three sounds into one", 0x2e5470, 3, { A("a"), A("b"), A("c") }, true, false, 3,
      { NUM("a", 0, 1, 0.7), NUM("b", 0, 1, 0.7), NUM("c", 0, 1, 0.7) } },
    { "ring", "Ring mod", "two sounds multiplied: metallic, robotic", 0x2e5470, 2, { A("a"), A("b") }, true, false, 0, { { 0 } } },
    { "filter", "Filter", "keeps some frequencies (RBJ biquad); cutoff wired adds octaves", 0x2f5b5b, 2, { A("in"), C("cutoff", 0) }, true, false, 4,
      { OPT("type", FILTERS, 7), LOGU("cutoff", 20, 18000, 1200, "Hz"), LOG("q", 0.1, 20, 0.707), NUMU("gain", -24, 24, 0, "dB") } },
    { "delay", "Echo", "repeats: time apart, feedback how many", 0x2f5b5b, 1, { A("in") }, true, false, 3,
      { NUMU("time", 0.01, 1, 0.18, "s"), NUM("feedback", 0, 0.95, 0.4), NUM("mix", 0, 1, 0.35) } },
    { "reverb", "Reverb", "a room (Freeverb): its size, how dull its walls", 0x2f5b5b, 1, { A("in") }, true, false, 3,
      { NUM("room", 0, 1, 0.6), NUM("damp", 0, 1, 0.4), NUM("mix", 0, 1, 0.3) } },
    { "distort", "Distortion", "overdrive: rounds the peaks off", 0x83314a, 1, { A("in") }, true, false, 2, { LOG("drive", 1, 50, 4), NUM("mix", 0, 1, 1) } },
    { "crush", "Bitcrush", "fewer bits, fewer samples: 8-bit grit", 0x83314a, 1, { A("in") }, true, false, 2, { INT("bits", 1, 16, 6), NUM("rate", 0.02, 1, 0.3) } },
    { "vocoder", "Vocoder", "the carrier (a buzz) speaks with the modulator's shape (a voice, noise)", 0x83314a, 2, { A("carrier"), A("modulator") }, true, false, 5,
      { INT("bands", 4, 32, 16), LOGU("low", 60, 1000, 120, "Hz"), LOGU("high", 1500, 12000, 6000, "Hz"), LOGU("release", 0.005, 0.3, 0.03, "s"), NUM("gain", 0, 8, 2) } },
    { "sample", "Sample", "a sound file: a .wav, an .sfx (sfxr) or another .soundgraph; speed and loop", 0x3c3c83, 1, { C("amp", 1) }, true, false, 5,
      { FILE_("file"), NUM("level", 0, 2, 1), LOG("speed", 0.25, 4, 1), NUMU("start", 0, 10, 0, "s"), OPT("loop", LOOPS, 2) } },
    { "stretch", "Paulstretch", "a sound file stretched many times slower, smeared into a pad (Paul Nasca's algorithm)", 0x3c3c83, 0, { { 0 } }, true, false, 4,
      { FILE_("file"), LOG("stretch", 1, 50, 8), LOGU("window", 0.05, 0.75, 0.25, "s"), NUM("level", 0, 2, 1) } },
    { "chorus", "Chorus", "three copies a little late and wavering: wide, thick", 0x2f5b5b, 1, { A("in") }, true, false, 3,
      { LOGU("rate", 0.05, 5, 0.8, "Hz"), NUMU("depth", 0.5, 15, 4, "ms"), NUM("mix", 0, 1, 0.5) } },
    { "flanger", "Flanger", "a very short echo sweeping: a jet passing", 0x2f5b5b, 1, { A("in") }, true, false, 4,
      { LOGU("rate", 0.05, 5, 0.3, "Hz"), NUMU("depth", 0.2, 8, 2.5, "ms"), NUM("feedback", -0.95, 0.95, 0.6), NUM("mix", 0, 1, 0.5) } },
    { "phaser", "Phaser", "all-pass stages sweeping: notches moving through the sound", 0x2f5b5b, 1, { A("in") }, true, false, 6,
      { LOGU("rate", 0.05, 5, 0.5, "Hz"), LOGU("low", 50, 2000, 300, "Hz"), LOGU("high", 500, 10000, 3000, "Hz"), INT("stages", 2, 12, 6),
        NUM("feedback", 0, 0.9, 0.5), NUM("mix", 0, 1, 0.5) } },
    { "compress", "Compressor", "loud parts turned down (above the threshold, by the ratio): even, punchy", 0x83314a, 1, { A("in") }, true, false, 5,
      { NUMU("threshold", -60, 0, -18, "dB"), LOG("ratio", 1, 20, 4), LOGU("attack", 0.0005, 0.2, 0.005, "s"), LOGU("release", 0.01, 1, 0.15, "s"),
        NUMU("makeup", 0, 24, 6, "dB") } },
};
enum { K_OUTPUT, K_OSC, K_NOISE, K_ENV, K_SLIDE, K_LFO, K_NUMBER, K_GAIN, K_MIX, K_RING, K_FILTER, K_DELAY, K_REVERB, K_DISTORT, K_CRUSH,
       K_VOCODER, K_SAMPLE, K_STRETCH, K_CHORUS, K_FLANGER, K_PHASER, K_COMPRESS, K_COUNT };

int sg_kinds(void) { return K_COUNT; }
const sg_kind *sg_kind_at(int i) { return i >= 0 && i < K_COUNT ? &soundgraph__KINDS[i] : NULL; }
int sg_kind_of(const char *name) { for (int i = 0; i < K_COUNT; i++) if (name && !strcmp(soundgraph__KINDS[i].name, name)) return i; return -1; }

void sg_defaults(sg_node *n) {
    const sg_kind *k = sg_kind_at(n->kind);
    for (int i = 0; k && i < k->nparam; i++) n->p[i] = k->p[i].def;
    n->file[0] = 0;
}

static double param(const sg_param *s, double v) {   // (Lua's M.param)
    if (s->options) { v = floor(v); return v < 1 ? 1 : v > s->options ? s->options : v; }
    if (v < s->min) v = s->min; else if (v > s->max) v = s->max;
    if (s->integer) v = floor(v + 0.5);
    return v;
}
void sg_check(sg_node *n) {
    const sg_kind *k = sg_kind_at(n->kind);
    for (int i = 0; k && i < k->nparam; i++) if (!k->p[i].file) n->p[i] = param(&k->p[i], n->p[i]);
}

// ---- the file ----------------------------------------------------------------------------------------------------

bool sg_parse(sg_graph *g, const char *json5, char *err, int errcap) {
    memset(g, 0, sizeof *g);
    value o;
    char e[160];
    if (!value_parse(json5, &o, e, sizeof e)) { if (err) SDL_snprintf(err, errcap, "%s", e); return false; }
    const value *ns = value_get(&o, "nodes"), *ls = value_get(&o, "links");
    for (int i = 0; ns && ns->kind == V_LIST && i < ns->count && g->nnodes < SG_NODES; i++) {
        const value *nv = &ns->items[i], *kv = value_get(nv, "kind"), *v;
        int kind = kv && kv->kind == V_STR ? sg_kind_of(kv->s) : -1;
        if (kind < 0) continue;
        sg_node *n = &g->nodes[g->nnodes++];
        memset(n, 0, sizeof *n);
        n->kind = kind;
        n->id = (v = value_get(nv, "id")) && v->kind == V_NUM ? (int)v->n : g->nnodes;
        n->x = (v = value_get(nv, "x")) && v->kind == V_NUM ? (float)v->n : 0;
        n->y = (v = value_get(nv, "y")) && v->kind == V_NUM ? (float)v->n : 0;
        sg_defaults(n);
        const value *data = value_get(nv, "data");
        const sg_kind *k = &soundgraph__KINDS[kind];
        for (int p = 0; p < k->nparam; p++) {
            const value *pv = data ? value_get(data, k->p[p].name) : NULL;
            if (!pv) continue;
            if (k->p[p].file) { if (pv->kind == V_STR) SDL_strlcpy(n->file, pv->s, sizeof n->file); }
            else if (pv->kind == V_NUM) n->p[p] = pv->n;
            else if (pv->kind == V_STR && k->p[p].options)
                for (int q = 0; q < k->p[p].options; q++) if (!strcmp(pv->s, k->p[p].names[q])) n->p[p] = q + 1;
        }
        sg_check(n);
    }
    for (int i = 0; ls && ls->kind == V_LIST && i < ls->count && g->nlinks < SG_LINKS; i++) {
        const value *lv = &ls->items[i], *v;
        sg_link *l = &g->links[g->nlinks++];
        memset(l, 0, sizeof *l);
        l->from = (v = value_get(lv, "from")) && v->kind == V_NUM ? (int)v->n : 0;
        l->to = (v = value_get(lv, "to")) && v->kind == V_NUM ? (int)v->n : 0;
        SDL_strlcpy(l->out, (v = value_get(lv, "out")) && v->kind == V_STR ? v->s : "out", sizeof l->out);
        SDL_strlcpy(l->input, (v = value_get(lv, "input")) && v->kind == V_STR ? v->s : "in", sizeof l->input);
    }
    value_free(&o);
    return true;
}

bool sg_load(sg_graph *g, const char *path, char *err, int errcap) {
    char *t = SDL_LoadFile(path, NULL);
    if (!t) { if (err) SDL_snprintf(err, errcap, "%s", SDL_GetError()); memset(g, 0, sizeof *g); return false; }
    bool ok = sg_parse(g, t, err, errcap);
    SDL_free(t);
    return ok;
}

static double soundgraph__r4(double v) { return round(v * 10000) / 10000; }

char *sg_write(const sg_graph *g) {
    value o = value_obj(), ls = value_list(), ns = value_list();
    for (int i = 0; i < g->nlinks; i++) {
        const sg_link *l = &g->links[i];
        value lv = value_obj();
        value_set(&lv, "from", value_num(l->from));
        value_set(&lv, "input", value_str(l->input));
        value_set(&lv, "out", value_str(l->out));
        value_set(&lv, "to", value_num(l->to));
        value_push(&ls, lv);
    }
    for (int i = 0; i < g->nnodes; i++) {
        const sg_node *n = &g->nodes[i];
        const sg_kind *k = &soundgraph__KINDS[n->kind];
        value nv = value_obj(), data = value_obj();
        for (int p = 0; p < k->nparam; p++)
            value_set(&data, k->p[p].name, k->p[p].file ? value_str(n->file) : value_num(soundgraph__r4(n->p[p])));
        value_set(&nv, "data", data);
        value_set(&nv, "id", value_num(n->id));
        value_set(&nv, "kind", value_str(k->name));
        value_set(&nv, "x", value_num(round(n->x)));
        value_set(&nv, "y", value_num(round(n->y)));
        value_push(&ns, nv);
    }
    value_set(&o, "links", ls);
    value_set(&o, "nodes", ns);
    char *body = value_write(&o);
    value_free(&o);
    const char *head = "// a sound graph (plugins/soundgraph; editor/engine/soundgraph.h): its nodes and the wires between them\n";
    size_t nh = strlen(head), nb = strlen(body);
    char *t = malloc(nh + nb + 1);
    memcpy(t, head, nh);
    memcpy(t + nh, body, nb + 1);
    free(body);
    return t;
}

bool sg_save(const sg_graph *g, const char *path) {
    char *t = sg_write(g);
    bool ok = SDL_SaveFile(path, t, strlen(t));
    free(t);
    return ok;
}

// ---- the kinds' arithmetic (soundgraph.lua's) -----------------------------------------------------------------

static double sg_tanh(double x) {
    if (x > 20) return 1;
    if (x < -20) return -1;
    double e = rp_exp(2 * x);
    return (e - 1) / (e + 1);
}
static double wave(int kind, double ph, double duty) {
    if (kind == 1) return rp_sin(TAU * ph);
    if (kind == 2) return ph < duty ? 1 : -1;
    if (kind == 3) return 2 * ph - 1;
    return ph < 0.5 ? (4 * ph - 1) : (3 - 4 * ph);
}
static void biquad(int kind, double f, double q, double db, double *c) {
    f = fmax(10, fmin(SG_RATE * 0.49, f));
    double w0 = TAU * f / SG_RATE, cw = rp_cos(w0), sw = rp_sin(w0), alpha = sw / (2 * fmax(0.05, q)), A = rp_pow(10, db / 40);
    double b0, b1, b2, a0, a1, a2;
    if (kind == 1) { b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = (1 - cw) / 2; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; }
    else if (kind == 2) { b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = (1 + cw) / 2; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; }
    else if (kind == 3) { b0 = alpha; b1 = 0; b2 = -alpha; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; }
    else if (kind == 4) { b0 = 1; b1 = -2 * cw; b2 = 1; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; }
    else if (kind == 5) { b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A; a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A; }
    else {
        double sa = 2 * sqrt(A) * alpha;
        if (kind == 6) {
            b0 = A * ((A + 1) - (A - 1) * cw + sa); b1 = 2 * A * ((A - 1) - (A + 1) * cw); b2 = A * ((A + 1) - (A - 1) * cw - sa);
            a0 = (A + 1) + (A - 1) * cw + sa; a1 = -2 * ((A - 1) + (A + 1) * cw); a2 = (A + 1) + (A - 1) * cw - sa;
        } else {
            b0 = A * ((A + 1) + (A - 1) * cw + sa); b1 = -2 * A * ((A - 1) + (A + 1) * cw); b2 = A * ((A + 1) + (A - 1) * cw - sa);
            a0 = (A + 1) - (A - 1) * cw + sa; a1 = 2 * ((A - 1) - (A + 1) * cw); a2 = (A + 1) - (A - 1) * cw - sa;
        }
    }
    c[0] = b0 / a0; c[1] = b1 / a0; c[2] = b2 / a0; c[3] = a1 / a0; c[4] = a2 / a0;
}

typedef struct buf_t { double *s; int n; } buf_t;   // a file's samples

typedef struct nstate {
    const sg_node *n;
    int kind, nin;
    double inp[SG_INS];
    struct nstate *src[SG_INS];
    double v;
    // the kinds' state
    double ph, x1, x2, y1, y2, last, acc, held, env, b0_, b1_, b2_, at_release;
    bool released;
    long long seed;
    double c[5];
    double *buf;                          // delay lines, combs...
    int n_buf, w;
    double *b2;                           // (more)
    int cw[8], cl[8], aw[4], al[4];
    double cs[8];
    double *comb[8], *all[4];
    double *bands;                        // vocoder: 14 a band
    buf_t file;
    double pos;
    double *px1, *py1;                    // phaser
} nstate;

static double sample_at(const buf_t *b, double pos) {   // linear between samples (Lua's: 1-based)
    long long i = (long long)floor(pos);
    if (i < 0 || i >= b->n) return 0;
    double a = b->s[i], c = i + 1 < b->n ? b->s[i + 1] : 0;
    return a + (c - a) * (pos - i);
}

static double step(nstate *s, double t) {
    const double *p = s->n->p;
    double *i = s->inp;
    switch (s->kind) {
    case K_OUTPUT: return i[0] * p[1];
    case K_OSC: {
        double f = p[1] * rp_pow(2, i[0]);
        s->ph = s->ph + f / SG_RATE;
        s->ph = s->ph - floor(s->ph);
        return wave((int)p[0], s->ph, p[2]) * p[3] * i[1];
    }
    case K_NOISE: {
        s->seed = s->seed * 16807 % 2147483647;
        double white = (double)s->seed / 1073741823.5 - 1, v = white;
        if ((int)p[0] == 2) {
            s->b0_ = 0.99765 * s->b0_ + white * 0.0990460;
            s->b1_ = 0.96300 * s->b1_ + white * 0.2965164;
            s->b2_ = 0.57000 * s->b2_ + white * 1.0526913;
            v = (s->b0_ + s->b1_ + s->b2_ + white * 0.1848) * 0.2;
        } else if ((int)p[0] == 3) {
            s->last = (s->last + 0.02 * white) / 1.02;
            v = s->last * 3.5;
        }
        return v * p[1] * i[0];
    }
    case K_ENV: {
        double a = p[0], d = p[1], su = p[2], h = p[3], r = p[4];
#define BEFORE(tt) ((tt) < a ? (a > 0 ? (tt) / a : 1) : ((tt) - a) < d ? 1 + (su - 1) * (d > 0 ? ((tt) - a) / d : 1) : su)
        if (t < h) return BEFORE(t);
        if (!s->released) { s->released = true; s->at_release = BEFORE(h); }
#undef BEFORE
        double u = t - h;
        if (r <= 0 || u >= r) return 0;
        return s->at_release * (1 - u / r);
    }
    case K_SLIDE: {
        double from = p[0], to = p[1], time = p[2], c = p[3];
        double k = c >= 0 ? (1 + c * 4) : 1 / (1 - c * 4);
        double u = t >= time ? 1 : t / time;
        return from + (to - from) * rp_pow(u, k);
    }
    case K_LFO: { double ph = t * p[1]; return p[3] + p[2] * wave((int)p[0], ph - floor(ph), 0.5); }
    case K_NUMBER: return p[0];
    case K_GAIN: return i[0] * p[0] * i[1];
    case K_MIX: return i[0] * p[0] + i[1] * p[1] + i[2] * p[2];
    case K_RING: return i[0] * i[1];
    case K_FILTER: {
        double mod = i[1];
        if (mod != s->last) { s->last = mod; biquad((int)p[0], p[1] * rp_pow(2, mod), p[2], p[3], s->c); }
        double x = i[0], *c = s->c;
        double y = c[0] * x + c[1] * s->x1 + c[2] * s->x2 - c[3] * s->y1 - c[4] * s->y2;
        if (y != y || fabs(y) > 1e6) y = 0;
        s->x2 = s->x1; s->x1 = x; s->y2 = s->y1; s->y1 = y;
        return y;
    }
    case K_DELAY: {
        double x = i[0], d = s->buf[s->w];
        s->buf[s->w] = x + d * p[1];
        s->w = (s->w + 1) % s->n_buf;
        return x * (1 - p[2]) + d * p[2];
    }
    case K_REVERB: {
        double fbk = p[0] * 0.28 + 0.7, damp = p[1] * 0.4, mix = p[2];
        double x = i[0], inp = x * 0.015, out = 0;
        for (int k = 0; k < 8; k++) {
            double *b = s->comb[k];
            double y = b[s->cw[k]];
            s->cs[k] = y * (1 - damp) + s->cs[k] * damp;
            b[s->cw[k]] = inp + s->cs[k] * fbk;
            s->cw[k] = (s->cw[k] + 1) % s->cl[k];
            out = out + y;
        }
        for (int k = 0; k < 4; k++) {
            double *b = s->all[k];
            double bo = b[s->aw[k]];
            double y = -out + bo;
            b[s->aw[k]] = out + bo * 0.5;
            s->aw[k] = (s->aw[k] + 1) % s->al[k];
            out = y;
        }
        return x * (1 - mix) + out * 3 * mix;
    }
    case K_DISTORT: { double x = i[0], norm = 1 / sg_tanh(p[0]); return x * (1 - p[1]) + sg_tanh(x * p[0]) * norm * p[1]; }
    case K_CRUSH: {
        double steps = rp_pow(2, p[0] - 1);
        s->acc = s->acc + p[1];
        if (s->acc >= 1) { s->acc = s->acc - 1; s->held = floor(i[0] * steps + 0.5) / steps; }
        return s->held;
    }
    case K_VOCODER: {
        int n = (int)p[0];
        double rel = rp_exp(-1 / (p[3] * SG_RATE)), att = rp_exp(-1 / (0.002 * SG_RATE));
        double c = i[0], m = i[1], out = 0;
        for (int k = 0; k < n; k++) {
            double *B = s->bands + k * 14;
            double yc = B[0] * c + B[1] * B[5] + B[2] * B[6] - B[3] * B[7] - B[4] * B[8];
            B[6] = B[5]; B[5] = c; B[8] = B[7]; B[7] = yc;
            double ym = B[0] * m + B[1] * B[9] + B[2] * B[10] - B[3] * B[11] - B[4] * B[12];
            B[10] = B[9]; B[9] = m; B[12] = B[11]; B[11] = ym;
            double e = fabs(ym), env = B[13];
            if (e > env) env = att * env + (1 - att) * e; else env = rel * env + (1 - rel) * e;
            B[13] = env;
            out = out + yc * env;
        }
        return out * p[4] * 8;
    }
    case K_SAMPLE: {
        int n = s->file.n;
        if (n == 0) return 0;
        if (s->pos >= n) { if ((int)p[4] == 2) s->pos = fmod(s->pos, n); else return 0; }
        double v = sample_at(&s->file, s->pos);
        s->pos = s->pos + p[2];
        return v * p[1] * i[0];
    }
    case K_STRETCH: {
        long long x = (long long)s->pos++;
        return (x < s->file.n ? s->file.s[x] : 0) * p[3];
    }
    case K_CHORUS: {
        int N = s->n_buf;
        double x = i[0], rate = p[0], depth = p[1] / 1000 * SG_RATE, mix = p[2], base = 0.015 * SG_RATE;
        s->buf[s->w % N] = x;
        double wet = 0;
        for (int v = 0; v <= 2; v++) {
            double d = base + depth * (0.5 + 0.5 * rp_sin(TAU * (rate * t + v / 3.0)));
            double r = s->w - d;
            double i0 = floor(r), f = r - i0;
            long long a0 = ((long long)i0 % N + N) % N, a1 = (((long long)i0 + 1) % N + N) % N;
            double a = s->buf[a0], b = s->buf[a1];
            wet = wet + a + (b - a) * f;
        }
        s->w++;
        return x * (1 - mix) + wet / 3 * mix * 1.2;
    }
    case K_FLANGER: {
        int N = s->n_buf;
        double x = i[0], rate = p[0], depth = p[1] / 1000 * SG_RATE, fb = p[2], mix = p[3];
        double d = 1 + depth * (0.5 + 0.5 * rp_sin(TAU * rate * t));
        double r = s->w - d, i0 = floor(r), f = r - i0;
        long long a0 = ((long long)i0 % N + N) % N, a1 = (((long long)i0 + 1) % N + N) % N;
        double a = s->buf[a0], b = s->buf[a1], y = a + (b - a) * f;
        s->buf[s->w % N] = x + y * fb;
        s->w++;
        return x * (1 - mix) + y * mix;
    }
    case K_PHASER: {
        int n = (int)p[3];
        double lo = p[1], hi = p[2], fb = p[4], mix = p[5];
        double f = lo * rp_pow(hi / lo, 0.5 + 0.5 * rp_sin(TAU * p[0] * t));
        double tn = rp_tan(PI_ * fmin(f, SG_RATE * 0.45) / SG_RATE), a = (tn - 1) / (tn + 1);
        double v = i[0] + s->last * fb;
        for (int k = 0; k < n; k++) {
            double y = a * v + s->px1[k] - a * s->py1[k];
            s->px1[k] = v; s->py1[k] = y;
            v = y;
        }
        s->last = v;
        return i[0] * (1 - mix) + v * mix;
    }
    case K_COMPRESS: {
        double thr = p[0], ratio = p[1], makeup = p[4];
        double att = rp_exp(-1 / (p[2] * SG_RATE)), rel = rp_exp(-1 / (p[3] * SG_RATE));
        double x = i[0], e = fabs(x);
        if (e > s->env) s->env = att * s->env + (1 - att) * e; else s->env = rel * s->env + (1 - rel) * e;
        double db = s->env > 1e-6 ? 20 * rp_log(s->env) / rp_log(10) : -120;
        double gr = db > thr ? (db - thr) * (1 - 1 / ratio) : 0;
        return x * rp_pow(10, (makeup - gr) / 20);
    }
    }
    return 0;
}

// ---- files: .wav, .sfx, .soundgraph (a Sample / Paulstretch node's) ----------------------------------------

static unsigned u16le(const unsigned char *b) { return b[0] | b[1] << 8; }
static unsigned u32le(const unsigned char *b) { return b[0] | b[1] << 8 | b[2] << 16 | (unsigned)b[3] << 24; }

static buf_t decode_wav(const unsigned char *b, size_t n) {   // (soundgraph.lua's M.decode_wav)
    buf_t out = { 0 };
    if (n < 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) return out;
    size_t pos = 12, data = 0, dlen = 0;
    int fmt = 0, ch = 1, bits = 16;
    unsigned rate = SG_RATE;
    while (pos + 8 <= n) {
        unsigned len = u32le(b + pos + 4);
        if (!memcmp(b + pos, "fmt ", 4) && pos + 24 <= n) {
            fmt = u16le(b + pos + 8); ch = u16le(b + pos + 10); rate = u32le(b + pos + 12); bits = u16le(b + pos + 22);
            if (fmt == 65534 && pos + 34 <= n) fmt = u16le(b + pos + 32);
        } else if (!memcmp(b + pos, "data", 4)) { data = pos + 8; dlen = len < n - pos - 8 ? len : n - pos - 8; }
        pos += 8 + (size_t)len + (len % 2);
    }
    if (!fmt || !data || ch < 1) return out;
    if (!((fmt == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) || (fmt == 3 && bits == 32))) return out;
    int bps = bits / 8;
    long long frames = (long long)(dlen / ((size_t)bps * ch));
    double *raw = malloc(sizeof(double) * (frames ? frames : 1));
    for (long long f = 0; f < frames; f++) {
        double sum = 0;
        for (int c = 0; c < ch; c++) {
            const unsigned char *q = b + data + (size_t)(f * ch + c) * bps;
            double v;
            if (fmt == 3) {
                int e = q[3], d = q[2];
                int sign = e >= 128 ? -1 : 1, ex = (e % 128) * 2 + d / 128;
                double man = (d % 128) * 65536.0 + q[1] * 256.0 + q[0];
                v = ex == 0 ? 0 : sign * (1 + man / 8388608) * rp_pow(2, ex - 127);
            } else if (bits == 8) v = (q[0] - 128) / 128.0;
            else {
                double x = 0, scale = rp_pow(2, bits - 1);
                for (int k = bps - 1; k >= 0; k--) x = x * 256 + q[k];
                if (x >= scale) x = x - 2 * scale;
                v = x / scale;
            }
            sum = sum + v;
        }
        raw[f] = sum / ch;
    }
    if (rate == SG_RATE || !rate) { out.s = raw; out.n = (int)frames; return out; }
    double k = (double)rate / SG_RATE;
    int m = (int)floor(frames / k);
    buf_t r = { raw, (int)frames };
    out.s = malloc(sizeof(double) * (m ? m : 1));
    for (int x = 0; x < m; x++) out.s[x] = sample_at(&r, x * k);
    out.n = m;
    free(raw);
    return out;
}

static int render_depth;
int sg_render_d(const sg_graph *g, const char *dir, double **out, sg_info *info);
#define render sg_render_d

static buf_t load_file(const char *dir, const char *name) {
    buf_t b = { 0 };
    if (!name || !*name) return b;
    char path[1400];
    SDL_snprintf(path, sizeof path, "%s%s", dir, name);
    const char *dot = strrchr(name, '.');
    if (!dot) return b;
    if (!SDL_strcasecmp(dot, ".wav")) {
        size_t n = 0;
        unsigned char *t = SDL_LoadFile(path, &n);
        if (t) { b = decode_wav(t, n); SDL_free(t); }
    } else if (!SDL_strcasecmp(dot, ".sfx")) {
        sfxr_params p;
        char e[100];
        if (sfxr_load(&p, path, e, sizeof e)) {
            float *s;
            int n = sfxr_render(&p, 1, 4, &s);
            b.s = malloc(sizeof(double) * (n ? n : 1));
            for (int i = 0; i < n; i++) b.s[i] = s[i];
            b.n = n;
            free(s);
        }
    } else if (!SDL_strcasecmp(dot, ".soundgraph") && render_depth < 4) {
        sg_graph *g = malloc(sizeof *g);
        char e[100];
        if (sg_load(g, path, e, sizeof e)) {
            render_depth++;
            double *s;
            b.n = render(g, dir, &s, NULL);
            b.s = s;
            render_depth--;
        }
        free(g);
    }
    return b;
}

static void fft(double *re, double *im, int n, int dir) {   // (soundgraph.lua's: the same order of operations)
    int j = 0;
    for (int i = 0; i <= n - 2; i++) {
        if (i < j) { double t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
        int m = n / 2;
        while (m >= 1 && j >= m) { j -= m; m /= 2; }
        j += m;
    }
    for (int len = 2; len <= n; len *= 2) {
        double ang = dir * TAU / len, wr = rp_cos(ang), wi = rp_sin(ang);
        int half = len / 2;
        for (int st = 0; st <= n - 1; st += len) {
            double cr = 1, ci = 0;
            for (int k = 0; k < half; k++) {
                int a = st + k, b = st + k + half;
                double xr = re[b] * cr - im[b] * ci, xi = re[b] * ci + im[b] * cr;
                re[b] = re[a] - xr; im[b] = im[a] - xi;
                re[a] = re[a] + xr; im[a] = im[a] + xi;
                double ncr = cr * wr - ci * wi, nci = cr * wi + ci * wr;
                cr = ncr; ci = nci;
            }
        }
    }
    if (dir < 0) for (int i = 0; i < n; i++) { re[i] /= n; im[i] /= n; }
}

static buf_t paulstretch(const buf_t *in, double stretch, double window_s, int want) {
    buf_t o = { 0 };
    int n = 2;
    while (n < window_s * SG_RATE) n *= 2;
    int half = n / 2;
    double *win = malloc(sizeof(double) * n), *old = calloc(half, sizeof(double)), *re = malloc(sizeof(double) * n), *im = malloc(sizeof(double) * n);
    for (int i = 0; i < n; i++) { double x = (double)i / (n - 1) * 2 - 1; win[i] = rp_pow(1 - x * x, 1.25); }
    o.s = malloc(sizeof(double) * (want + n));
    double pos = 0, stp = half / stretch;
    long long rnd = 1 * 7919 % 2147483646 + 1;
    int len = in->n;
    while (o.n < want) {
        long long p0 = (long long)floor(pos);
        for (int i = 0; i < n; i++) { long long k = p0 + i; re[i] = (k < len ? in->s[k] : 0) * win[i]; im[i] = 0; }
        fft(re, im, n, 1);
        for (int i = 0; i < n; i++) {
            double mag = sqrt(re[i] * re[i] + im[i] * im[i]);
            rnd = rnd * 16807 % 2147483647;
            double ph = (double)rnd / 2147483647 * TAU;
            re[i] = mag * rp_cos(ph); im[i] = mag * rp_sin(ph);
        }
        fft(re, im, n, -1);
        for (int i = 0; i < half; i++) {
            o.s[o.n++] = (old[i] + re[i] * win[i]) * 0.9;
            old[i] = re[half + i] * win[half + i];
        }
        pos = pos + stp;
        if (pos >= len) break;
    }
    double peak = 0, p1 = 0;
    for (int i = 0; i < o.n; i++) if (fabs(o.s[i]) > peak) peak = fabs(o.s[i]);
    for (int i = 0; i < len; i++) if (fabs(in->s[i]) > p1) p1 = fabs(in->s[i]);
    if (peak > 0) { double k = p1 / peak; for (int i = 0; i < o.n; i++) o.s[i] = o.s[i] * k; }
    free(win); free(old); free(re); free(im);
    return o;
}

// ---- the render --------------------------------------------------------------------------------------------------

static int soundgraph__find(const sg_graph *g, int id) { for (int i = 0; i < g->nnodes; i++) if (g->nodes[i].id == id) return i; return -1; }

static void soundgraph__visit(const sg_graph *g, int ni, char *st, int *order, int *no) {   // (inputs first, from the Output back)
    if (st[ni]) return;
    st[ni] = 1;
    const sg_kind *k = &soundgraph__KINDS[g->nodes[ni].kind];
    for (int x = 0; x < k->nin; x++)
        for (int l = 0; l < g->nlinks; l++)
            if (g->links[l].to == g->nodes[ni].id && !strcmp(g->links[l].input, k->in[x].name)) {
                int f = soundgraph__find(g, g->links[l].from);
                if (f >= 0) soundgraph__visit(g, f, st, order, no);
            }
    st[ni] = 2;
    order[(*no)++] = ni;
}

int sg_render_d(const sg_graph *g, const char *dir, double **out, sg_info *info) {
    *out = NULL;
    if (info) memset(info, 0, sizeof *info);
    int outi = -1;
    for (int i = 0; i < g->nnodes && outi < 0; i++) if (g->nodes[i].kind == K_OUTPUT) outi = i;
    if (outi < 0) { if (info) SDL_strlcpy(info->err, "no Output node", sizeof info->err); return 0; }
    int order[SG_NODES], no = 0;
    char st[SG_NODES] = { 0 };
    soundgraph__visit(g, outi, st, order, &no);
    int N = (int)floor(fmax(0.01, fmin(SG_MAX_LENGTH, g->nodes[outi].p[0])) * SG_RATE);
    nstate *ns = calloc(no, sizeof *ns), *of[SG_NODES] = { 0 };
    for (int j = 0; j < no; j++) {
        nstate *s = &ns[j];
        const sg_node *n = &g->nodes[order[j]];
        const sg_kind *k = &soundgraph__KINDS[n->kind];
        const double *p = n->p;
        s->n = n; s->kind = n->kind; s->nin = k->nin;
        for (int x = 0; x < k->nin; x++) s->inp[x] = k->in[x].def;
        of[order[j]] = s;
        switch (n->kind) {
        case K_NOISE: s->seed = (long long)floor(p[2]) * 7919 % 2147483646 + 1; break;
        case K_FILTER: biquad((int)p[0], p[1], p[2], p[3], s->c); s->last = 0; break;
        case K_DELAY: s->n_buf = (int)fmax(1, floor(p[0] * SG_RATE)); s->buf = calloc(s->n_buf, sizeof(double)); break;
        case K_REVERB: {
            static const int COMBS[8] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 }, ALLS[4] = { 556, 441, 341, 225 };
            for (int q = 0; q < 8; q++) { s->comb[q] = calloc(COMBS[q], sizeof(double)); s->cl[q] = COMBS[q]; }
            for (int q = 0; q < 4; q++) { s->all[q] = calloc(ALLS[q], sizeof(double)); s->al[q] = ALLS[q]; }
            break;
        }
        case K_CRUSH: s->acc = 1; break;
        case K_VOCODER: {
            int nb = (int)p[0];
            double lo = p[1], hi = p[2], ratio = rp_pow(hi / lo, 1.0 / fmax(1, nb - 1)), q = sqrt(ratio) / (ratio - 1) * 1.4;
            s->bands = calloc((size_t)nb * 14, sizeof(double));
            for (int b = 0; b < nb; b++) biquad(3, lo * rp_pow(ratio, b), q, 0, s->bands + b * 14);
            break;
        }
        case K_SAMPLE: s->file = load_file(dir, n->file); s->pos = floor(p[3] * SG_RATE); break;
        case K_STRETCH: {
            buf_t f = load_file(dir, n->file);
            if (f.n) { s->file = paulstretch(&f, p[1], p[2], N); free(f.s); }
            break;
        }
        case K_CHORUS: s->n_buf = (int)floor(0.05 * SG_RATE) + 2; s->buf = calloc(s->n_buf, sizeof(double)); break;
        case K_FLANGER: s->n_buf = (int)floor(0.02 * SG_RATE) + 2; s->buf = calloc(s->n_buf, sizeof(double)); break;
        case K_PHASER: s->px1 = calloc(12, sizeof(double)); s->py1 = calloc(12, sizeof(double)); break;
        }
    }
    for (int j = 0; j < no; j++) {        // its wires: what each input reads
        const sg_node *n = ns[j].n;
        const sg_kind *k = &soundgraph__KINDS[n->kind];
        for (int x = 0; x < k->nin; x++)
            for (int l = g->nlinks - 1; l >= 0; l--)   // (the last wire into an input counts, as Lua's table)
                if (g->links[l].to == n->id && !strcmp(g->links[l].input, k->in[x].name)) {
                    int f = soundgraph__find(g, g->links[l].from);
                    ns[j].src[x] = f >= 0 ? of[f] : NULL;
                    break;
                }
    }
    double *s = malloc(sizeof(double) * (N ? N : 1)), peak = 0;
    int clipped = 0, fade = (int)floor(0.004 * SG_RATE);
    for (int x = 1; x <= N; x++) {
        double t = (double)(x - 1) / SG_RATE, v = 0;
        for (int j = 0; j < no; j++) {
            nstate *nd = &ns[j];
            for (int q = 0; q < nd->nin; q++) if (nd->src[q]) nd->inp[q] = nd->src[q]->v;
            v = step(nd, t);
            if (v != v) v = 0;
            nd->v = v;
        }
        if (v > 0.98 || v < -0.98) { clipped++; v = sg_tanh(v); }
        if (x > N - fade) v = v * (N - x) / fade;
        if (fabs(v) > peak) peak = fabs(v);
        s[x - 1] = v;
    }
    for (int j = 0; j < no; j++) {
        free(ns[j].buf); free(ns[j].bands); free(ns[j].file.s); free(ns[j].px1); free(ns[j].py1);
        for (int q = 0; q < 8; q++) free(ns[j].comb[q]);
        for (int q = 0; q < 4; q++) free(ns[j].all[q]);
    }
    free(ns);
    if (info) { info->peak = peak; info->clipped = clipped; info->nodes = no; }
    *out = s;
    return N;
}

int sg_render(const sg_graph *g, const char *dir, float **out, sg_info *info) {
    double *s;
    int n = render(g, dir ? dir : "", &s, info);
    *out = malloc(sizeof(float) * (n ? n : 1));
    for (int i = 0; i < n; i++) (*out)[i] = (float)s[i];
    free(s);
    return n;
}

bool sg_write_wav(const float *s, int n, const char *path) { return sfxr_save_wav(s, n, path); }

// (this file's macros end with it: Replay2 builds as one translation unit, replay.c)
#undef OPT
#undef NUM
#undef NUMU
#undef LOG
#undef LOGU
#undef INT
#undef FILE_
#undef A
#undef C
#undef render
