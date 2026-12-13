// soundgraph.h: sound effects made as node graphs (.soundgraph files, JSON5): oscillators, noise, envelopes, slides
// and LFOs into filters, echoes, a reverb, a vocoder... into one Output, rendered offline to samples (44100 a second,
// mono, -1..1). The soundgraph plugin edits them (plugins/soundgraph). Replay's (runtime/soundgraph.lua): the same
// kinds, settings and samples.
//
//   sg_graph g; sg_load(&g, "assets/laser.soundgraph", err, cap);
//   float *s; int n = sg_render(&g, "assets/", &s, &info);   // free(s)
//
// A file: { nodes: [ { id: 1, kind: "osc", x: 0, y: 0, data: { freq: 440 } }, ... ],
//           links: [ { from: 1, out: "out", to: 2, input: "in" }, ... ] }
// A node's data holds its settings (missing: its default). Two kinds of wire: audio (-1..1) and control (an
// envelope 0..1, a slide or an LFO in octaves...). Unwired control inputs do nothing (pitch 0, amp 1). Wires that loop
// back are read a sample late. Filters: RBJ's cookbook biquads; the reverb: Freeverb; Paulstretch: Paul Nasca's.
#pragma once
#include <stdbool.h>

enum { SG_RATE = 44100, SG_NODES = 256, SG_LINKS = 512, SG_PARAMS = 6, SG_INS = 3 };
#define SG_MAX_LENGTH 10.0                // seconds: the most an Output renders

typedef struct sg_param {
    const char *name;
    double min, max, def;
    const char *unit;
    int options;                          // > 0: a choice of these (1-based), names in `names`
    const char *const *names;
    bool log, integer, file;              // file: a sound file's name (.wav, .sfx, .soundgraph)
} sg_param;

typedef struct sg_pin { const char *name; bool control; double def; } sg_pin;

typedef struct sg_kind {
    const char *name, *title, *about;
    unsigned color;                       // 0xRRGGBB: its header
    int nin;
    sg_pin in[SG_INS];
    bool has_out, out_control;
    int nparam;
    sg_param p[SG_PARAMS];
} sg_kind;

typedef struct sg_node {
    int id, kind;                         // kind: sg_kind_at's index
    float x, y;
    double p[SG_PARAMS];                  // its settings (checked: sg_check)
    char file[256];                       // (a file setting's value)
} sg_node;

typedef struct sg_link { int from, to; char out[16], input[16]; } sg_link;

typedef struct sg_graph {
    sg_node nodes[SG_NODES];
    int nnodes;
    sg_link links[SG_LINKS];
    int nlinks;
} sg_graph;

typedef struct sg_info { double peak; int clipped, nodes; char err[128]; } sg_info;

int sg_kinds(void);                       // how many kinds
const sg_kind *sg_kind_at(int i);
int sg_kind_of(const char *name);         // -1: none
void sg_defaults(sg_node *n);             // its kind's defaults
void sg_check(sg_node *n);                // its settings into their ranges
bool sg_parse(sg_graph *g, const char *json5, char *err, int errcap);
bool sg_load(sg_graph *g, const char *path, char *err, int errcap);
char *sg_write(const sg_graph *g);        // canonical JSON5 (malloc'd)
bool sg_save(const sg_graph *g, const char *path);
// the samples (malloc'd: *out, free it) -> how many; dir: where its Sample / Paulstretch nodes' files are ("": here)
int sg_render(const sg_graph *g, const char *dir, float **out, sg_info *info);
int sg_render_d(const sg_graph *g, const char *dir, double **out, sg_info *info);   // (the same, in doubles: the tests')
bool sg_write_wav(const float *s, int n, const char *path);   // 16-bit mono
