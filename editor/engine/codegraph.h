// codegraph.h: C and C² code as a node graph (Replay's plugins/nodegraph, its level 1: read-only). No drawing here:
// the nodegraph plugin draws what this makes (ui2d_graph), so it's tested headless.
//
// One node per statement. A file's functions are frames, stacked top to bottom; inside one the flow runs left to
// right (Blender / UE style): each statement right of the one before, an if's branches on rows of their own to its
// right (then on its row, else below), a loop's body on the row under it (its last statement wired back to it), a
// switch's cases under it. return, break, continue and goto end the flow. The file's other things (#import, globals,
// types) are nodes in a frame of their own on top.
// Variables: a statement that declares one (a function's parameters: its header node) has an output for it, wired
// to each statement after that reads it (scopes kept: a block's names end with it). As in Replay, a name read
// often (CG_CHIP_READS times or more), a parameter, or a read far below (CG_CHIP_LINES) gets no wire: the code shows it.
//
// Annotations (Replay's, as C comments; kept in the code, so the graph's look travels with it):
//   //@node dx=40 dy=-12 color=#e06c75 alpha=0.6 via=...   on its own line right above a statement: an offset from
//                                                         where the layout puts it, its colour, its wires' ties
//   //@frame dx=0 dy=80                                    in a function's body (its first lines): the function moved
//   //@comment dx=0 dy=-20 w=300 h=120 title=Movement      a box behind nodes, from the function's header
//   //@tie id=t1 dx=300 dy=40                             a tie: wires listing it in their via pass through it
// via=dt:t1/t2,pos:t1,@flow:t3 on a node: the wires into its inputs (by variable; @flow: its flow wires) pass
// these ties, in order. Moving, deleting a statement takes its //@node line with it.
//   //@expr slot=2 dx=-30 dy=12                          above a statement (with its //@node): its expression node for
//                                                         argument 2 moved (color=, alpha=, via= as //@node's)
// Expression nodes: a statement that is a call (f(...);), or sets or returns one (x = f(...)), has a node of its own
// for each argument that's more than a name, a member or a literal (f(a + b, g(c))): under the statement, its code,
// its variables wired in, its value wired to the statement's input for that argument ("arg 2").
#pragma once
#include <stdbool.h>

enum { CG_FILE, CG_FUNC, CG_STMT, CG_DECL, CG_CALL, CG_IF, CG_LOOP, CG_SWITCH, CG_CASE, CG_RETURN, CG_JUMP, CG_LABEL,
       CG_DIRECTIVE, CG_GLOBAL, CG_EXPR, CG_KINDS };
enum { CG_NEXT, CG_THEN, CG_ELSE, CG_BODY };   // a node's flow outputs (next: on its header)
enum { CG_PINS = 12, CG_LINES = 5, CG_CHIP_READS = 4, CG_CHIP_LINES = 40 };

typedef struct cg_node {
    int kind, frame;                      // its frame (cg_graph.frames)
    int line, end_line, pos, end;         // where in the source (lines from 1; bytes: pos .. end: a compound's header)
    int full_end;                         // the end of the whole statement (an if, a loop: with its body; a function: its })
    int prev, next;                       // the statements before and after it in its block (-1: none)
    char title[48];
    char text[CG_LINES][64];              // its code, in lines (cut with "~")
    int ntext;
    int nports, port[3];                  // flow outputs besides next: CG_THEN, CG_ELSE, CG_BODY
    bool flow_in, flow_out;               // (a function's header: no flow in; a jump: no flow out)
    char outs[CG_PINS][32];               // the variables it declares (wired ones)
    int nouts;
    char ins[CG_PINS][32];                // the variables it reads (wired ones)
    int nins;
    float x, y, w, h;
    float dx, dy, alpha;                  // its //@node: an offset, a see-through (1: none)
    unsigned color;                       // 0xRRGGBB + 1 (0: none)
    char via[160];
    int tag_pos, tag_end;                 // its //@node line (bytes: from its //, past its line's end; -1: none); an expression's: its //@expr
    int tags_pos;                         // where all its annotation lines start (//@node and its expressions' //@expr; -1: none)
    int parent, slot;                     // an expression (CG_EXPR): the statement it feeds, and which argument (1 on; else -1, 0)
} cg_node;
typedef struct cg_edge { int from, port, to; bool back; } cg_edge;   // the flow
typedef struct cg_link { int from, out, to, in; } cg_link;           // a variable: from its declaration (outs[out]) to a read (ins[in])
typedef struct cg_frame { char title[96]; float x, y, w, h; int head;
    float dx, dy; int tag_pos, tag_end;   // its //@frame
    int body;                             // where its annotations go: the line after its '{' (the file's: 0)
} cg_frame;
typedef struct cg_comment { int frame; float x, y, w, h, dx, dy; char title[64]; unsigned color; int tag_pos, tag_end; } cg_comment;
typedef struct cg_tie { int frame; char id[16]; float x, y, dx, dy; int tag_pos, tag_end; } cg_tie;

typedef struct cg_metrics { float header_h, row_h, pad, char_w, title_char_w, gap_x, gap_y, min_w, max_w, wrap_w; } cg_metrics;

typedef struct cg_graph {
    cg_node *nodes; int nnodes, capnodes;
    cg_edge *edges; int nedges, capedges;
    cg_link *links; int nlinks, caplinks;
    cg_frame *frames; int nframes, capframes;
    cg_comment *comments; int ncomments, capcomments;
    cg_tie *ties; int nties, capties;
    int functions, statements;
    float w, h;                           // the whole graph's size
    char err[160];                        // what couldn't be read ("" : all of it)
} cg_graph;

void cg_metrics_default(cg_metrics *m);   // ui2d_graph's default look's sizes
bool cg_build(cg_graph *g, const char *src, int len, const cg_metrics *m);   // false: nothing read (g->err)
void cg_free(cg_graph *g);
const char *cg_kind_name(int kind);
// a node's rows as ui2d_graph declares them: its inputs, its text, its flow ports (then, else, body), its outputs
int cg_rows(const cg_node *n);

// editing (the graph's edits are the text's): each returns the new text (malloc'd: free it; its length in *len),
// or NULL when it can't be done. Whole lines where a statement has its lines to itself; else its bytes alone.
char *cg_replace(const char *src, int len, const cg_node *n, const char *text, int *out_len);   // its code (a compound: its header)
char *cg_delete(const char *src, int len, const cg_node *n, int *out_len);                     // the whole statement
char *cg_swap(const char *src, int len, const cg_node *a, const cg_node *b, int *out_len);     // two siblings (a before b)
char *cg_insert_after(const char *src, int len, const cg_node *n, const char *text, int *out_len);   // a new line after it, its indent
char *cg_insert_first(const char *src, int len, const cg_node *head, const char *text, int *out_len);   // a function's first statement
char *cg_move_after(const char *src, int len, const cg_node *what, const cg_node *after, int *out_len);   // a statement after another (re-indented)
// an annotation's line: tag_pos >= 0: that line becomes line ("": gone); else line goes in before the line at
// insert_before, with its indent. line: "//@node dx=40 dy=0" and so on.
char *cg_tag_line(const char *src, int len, int tag_pos, int tag_end, int insert_before, const char *line, int *out_len);
// a value of an annotation line's key=value ("" when it has none)
void cg_tag_get(const char *line, const char *key, char *out, int cap);
void cg_frame_fit(cg_graph *g, int frame, float pad);
int cg_sizeof(int which);   // sizeof cg_node, cg_frame, cg_comment, cg_tie, cg_graph (0..4): a plugin's copies checked   // a frame made to hold its nodes, comments, ties (pad: 16)

