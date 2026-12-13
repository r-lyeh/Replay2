// cgscope.h: the node graph's scope map (Replay's plugins/nodegraph/resolve.lua, for C and C²; NODEGRAPH_PARITY 1).
//
// Every name in a file to the declaration it means: functions, globals, types (typedef, struct / union / enum
// tags), a function's parameters, locals (a block's: they end with it; a for's: with its body), what each hides,
// and every use. Read from the tokens (comments, strings, characters and preprocessor lines left out), as codegraph.c
// reads its statements; a name it can't place (a library's, a macro's) is a use with no declaration: global.
//
// cg_same_bindings is Replay's same_bindings: after an edit (a move, a delete, a rename, a rewire), every use the edit
// didn't touch still means the same declaration (or stays global), so an edit can't capture a name or leave one
// meaning another. map: an old position to its new one (-1: gone), as cg_posmap gives for a splice or a move.
#pragma once
#include <stdbool.h>

enum { CGD_FUNC, CGD_GLOBAL, CGD_TYPE, CGD_PARAM, CGD_LOCAL };

typedef struct cg_decl {
    char name[64];
    int pos, end;                         // where it's declared (its name's bytes)
    int kind, depth;                      // CGD_*; its block depth (0: the file)
    int scope_end;                        // where it stops being seen (the file's end, its block's })
    int shadows;                          // the declaration it hides (-1: none)
    int nrefs;                            // its uses
} cg_decl;
typedef struct cg_use { int pos, end, decl; } cg_use;   // decl: -1 when global (none in the file)

typedef struct cg_scope {
    cg_decl *decls; int ndecls, capdecls;
    cg_use *uses; int nuses, capuses;
} cg_scope;

bool cg_scope_build(cg_scope *s, const char *src, int len);
void cg_scope_free(cg_scope *s);
int  cg_scope_at(const cg_scope *s, int pos);   // the declaration a name at pos means (declared or used there; -1: none)
int  cg_scope_uses(const cg_scope *s, int decl, int *pos, int cap);   // its uses' positions -> how many

// an old position to the new one
typedef struct cg_seg { int from, to, delta; } cg_seg;   // old [from, to): moved by delta
typedef struct cg_posmap { int n; cg_seg seg[4]; int *old_ix, *new_at; } cg_posmap;   // (old_ix / new_at: cg_posmap_texts')
void cg_posmap_splice(cg_posmap *m, int len, int at, int removed, int inserted);   // bytes at..at+removed replaced
void cg_posmap_move(cg_posmap *m, int len, int from, int to, int dest);           // from..to cut, put at dest (old bytes)
// from the texts before and after an edit (codegraph's: they re-indent what they move): their characters but
// spaces compared, what's alike at both ends kept, the middle either rotated (a move: one part now after the other)
// or replaced (a splice). cg_posmap_free it
bool cg_posmap_texts(cg_posmap *m, const char *a, int alen, const char *b, int blen);
void cg_posmap_free(cg_posmap *m);
int  cg_posmap_map(const cg_posmap *m, int pos);                                  // -1: gone
// every old use (but those at except[], old positions) still means the same declaration. false: *bad_pos is the
// first that doesn't (old position)
bool cg_same_bindings(const cg_scope *old_s, const cg_scope *new_s, const cg_posmap *map, const int *except, int nexcept, int *bad_pos);
