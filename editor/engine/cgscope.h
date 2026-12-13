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

int  cg_fstring_names(const char *src, int pos, int end, int (*out)[2], int max);   // the names in the {} of f"..." at pos .. end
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

// rename by scope (Replay's edits.lua rename): a declaration and every use of it get the new name; the rest kept.
// -> the new text (malloc'd), or NULL and why: not a name, a keyword, or the new name would take another
// declaration's uses or be taken by one (a capture: every other name must still mean what it did)
char *cg_rename(const char *src, int len, int decl_pos, const char *name, int *out_len, char *why, int whycap);
int  cg_decl_named(const char *src, int len, int from, int to, const char *name);   // a declaration of it in from..to (its position; -1: none)

// rewire / unwire (Replay's edits.lua rewire and disconnect): the reads of name in from..to (meaning old_decl, its
// position; -1: whichever) read the variable declared at new_decl instead, or a placeholder of old_decl's type (0,
// false, "", NULL, (T){ 0 }). Writes (x =, x++, &x) stay. -> the new text (malloc'd), or NULL and why: nothing
// reads it there, it's assigned there, it reads that already, it isn't visible there, another name would change.
char *cg_rewire(const char *src, int len, int from, int to, const char *name, int old_decl, int new_decl, int *out_len, char *why, int whycap);
char *cg_unwire(const char *src, int len, int from, int to, const char *name, int old_decl, int *out_len, char *why, int whycap);
int  cg_read_decl(const char *src, int len, int from, int to, const char *name);   // what the first read of name in from..to means (-1: none here)
void cg_placeholder(const char *src, int len, int decl_pos, char *out, int cap);    // a value of its type ("0" when unsure)
// every reference to the declaration a name at decl_pos means (Replay's pinned references, go to definition): its
// declaration first ('d'), then each use, written ('w': x =, x++, &x) or read ('r') -> how many (0: none there)
int  cg_refs(const char *src, int len, int decl_pos, int *pos, char *kinds, int cap);
