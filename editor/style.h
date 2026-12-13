// style.h: the editor's look: our theme (ux_theme: colours, sizes, motion), its mode (light, dark) and accent, a
// font scale; its screen (Save / Preset / Cancel) and its file (replay.ini beside the executable: its [theme]).
#pragma once
#include "ux/ux.h"
#include <stdbool.h>
#include <stddef.h>

enum { STYLE_ACCENTS = 8 };
extern const char *const style_accents[STYLE_ACCENTS];   // "neutral", "violet", "blue", "green", "amber", "orange", "coral", "rose"
typedef struct style {
    int mode;                             // 0 light, 1 dark
    int accent;                           // style_accents's
    float font_scale;                     // the text's sizes times it
    ux_theme th;                          // its colours, its sizes (th.text, th.text_sm: before the font scale)
} style;

void style_defaults(style *s, int mode, int accent);   // the look for a mode and an accent
const style *style_get(void);             // the one in effect (dark, neutral until set)
void  style_set(const style *s);
void  style_theme(ux_theme *out);         // the theme in effect, for our ux (the font scale applied, the rows' height from it)
bool  style_save(const style *s, const char *path);
bool  style_load(style *s, const char *path, const char *section);   // false: no file, or no such section (s untouched)
// any section of the ini: its lines (blank ones and ; comments skipped), and written over (the rest kept)
int   ini_read(const char *path, const char *section, char (*lines)[1024], int max);
bool  ini_write(const char *path, const char *section, const char *const *lines, int n);
// the screen: a window while *open (drawn last: over everything). Changes show at once; Save writes them to path,
// Cancel (or Esc, or the x) puts back what was there when it opened. True on the frame it saved.
bool  style_screen(ux *x, bool *open, const char *path);
