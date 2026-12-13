// ux_code.h: a code editor on ux (editor/ux): the Code panel's, in place of CUI's. Replay's was lite's; this keeps
// its ways (and CUI's keys): mono text in a buffer of the caller's, a gutter of line numbers (a click there: the line;
// in its left edge: a breakpoint), C / C² / JSON coloured ("plain": a text area, no gutter), the line a mark names lit (an error, where it stopped, a
// breakpoint), the caret's bracket and its partner boxed, find (Ctrl+F) and go to line (Ctrl+G) bars over it.
//
// Keys, while it has them (a click in it): arrows, Ctrl+arrows by word, Home (the line's first character, then its
// start), End, Page Up / Down, Ctrl+Home / End; Shift extends; Ctrl+A; Ctrl+C / X / V (the whole line with nothing
// selected); Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z; Tab and Shift+Tab indent and outdent the selected lines; Enter keeps the
// indentation (a level more after { ( [, the } on its own line); a } typed on a blank line goes a level back; Ctrl+/
// comments or uncomments the lines; Ctrl+D selects the word; Ctrl+M goes to the matching bracket; F3 / Shift+F3 the
// next or last found; Escape: the selection gone. Double-click: a word, triple-click: a line. A right click: its menu.
//
// Replay's (lite's plugins): brackets and quotes typed in pairs (typed over the closing one; Backspace between: both);
// completion from the text's words and C's (2 letters on, Ctrl+Space: now; Up / Down, Tab / Enter, Escape); the
// word at the caret's others lit; indent guides and a line guide (column 120); whitespace shown (its menu, Show);
// brackets in colours by depth; #rrggbb underlined in its colour; bookmarks (Ctrl+F2, F2, Shift+F2); a macro
// (Ctrl+Shift+; records, Ctrl+; plays, one undo step); Lines: sort, align on =, reflow, trim; Ctrl+wheel / Ctrl+= /
// Ctrl+- / Ctrl+0: its text's size; its indentation read from it (tabs, or 2 / 4 / 8 spaces).
#pragma once
#include "ux.h"

typedef struct ux_code ux_code;
typedef enum ux_code_mark_kind { UX_CODE_ERROR = 1, UX_CODE_STOP, UX_CODE_BREAK } ux_code_mark_kind;
typedef struct ux_code_mark { int line, kind; } ux_code_mark;   // (line: 1 based)
typedef struct ux_code_opts {
    const char *lang;                     // "c" (C, C², C headers), "json", "text", "plain" (a text area: no gutter, no minimap, nothing completed)
    bool read_only;
    const ux_code_mark *marks; int nmarks;
    int tab;                              // columns an indentation level (4)
    float size;                           // the text's (points; 0: the theme's body)
    const char *placeholder;              // shown while it's empty
    bool definitions;                     // its menu has "Go to definition" (F12, Ctrl+click: result.definition)
} ux_code_opts;
typedef struct ux_code_result {
    bool changed, refused, focused;       // the text changed; an edit that didn't fit (dropped); it has the keys
    int caret, anchor;                    // byte offsets
    int line, column, lines;              // the caret's (1 based), how many lines
    int toggle_line;                      // the gutter's left edge clicked: that line's breakpoint (0 none)
    int definition;                       // F12, Ctrl+click or its menu: the offset whose definition is wanted (-1 none)
    bool f9;                              // F9 pressed while it had the keys (a breakpoint on the caret's line)
    int hover, hover_end;                 // the word under the mouse (its bytes; -1 none): a debugger's value for it
    ui2d_rect hover_rect;                 // (where it is)
    int goto_graph;                       // its menu's Go to graph: the line (1 based; 0 none)
} ux_code_result;

ux_code *ux_code_new(void);
void ux_code_free(ux_code *c);
// drawn in r, the text in buf (cap bytes, terminated), edited in place
ux_code_result ux_code_show(ux *x, ux_code *c, ui2d_rect r, char *buf, int cap, const ux_code_opts *o);
void ux_code_goto(ux_code *c, int line, int column);   // next frame: the caret there (1 based), the keys its, in view
void ux_code_select(ux_code *c, int anchor, int caret);
void ux_code_forget(ux_code *c);         // its text replaced from outside: its undo history gone
int  ux_code_tidy(ux_code *c, bool final_newline);   // (before a save) its lines' trailing spaces gone (not the caret's), a last newline: one undo step -> changes
typedef struct ux_code_status_info { float zoom; bool tabs; int tab; bool recording; int bookmarks, carets; } ux_code_status_info;
void ux_code_status(const ux_code *c, ux_code_status_info *si);   // (a status bar's: its zoom, its indentation, a macro recording...)

// a tip of C code (a declaration and its comments, lines by \n), coloured as the code panel colours it, opaque, on top
void ux_code_tip(ux *x, ui2d_rect r, const char *id, const char *text);
