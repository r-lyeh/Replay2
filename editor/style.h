// style.h: the editor's look: our theme (ux_theme: colours, sizes, motion), its mode (light, dark) and accent, a
// font scale; its screen (Save / Preset / Cancel) and its file (replay.ini beside the executable: its [theme]).
#pragma once
#include "ux/ux.h"
#include <stdbool.h>
#include <stddef.h>

enum { STYLE_ACCENTS = 8, STYLE_CUSTOM = STYLE_ACCENTS };   // (accent STYLE_CUSTOM: the user's own colour, style.custom)
extern const char *const style_accents[STYLE_ACCENTS];   // "neutral", "violet", "blue", "green", "amber", "orange", "coral", "rose"
typedef struct style {
    int mode;                             // 0 light, 1 dark
    int accent;                           // style_accents's, or STYLE_CUSTOM
    int pin_look;                         // the panels' pins: ux_dock_set_pin_look's
    ui2d_color custom;                    // the user's own accent (accent STYLE_CUSTOM; kept while another is picked)
    float font_scale;                     // the text's sizes times it
    ux_theme th;                          // its colours, its sizes (th.text, th.text_sm: before the font scale)
    float row_k;                          // a row's height: the text's times it (1.85; less: less padding in fields)
    float row_min;                        // and at least this (points; 22)
    float bar;                            // the top bar's height (points; 42)
    char lang[8];                         // the editor's language: a column of strings.csv ("EN"); "": the system's
} style;

void style_defaults(style *s, int mode, int accent);   // the look for a mode and an accent
void style_defaults_custom(style *s, int mode, ui2d_color accent);   // the look for a mode and the user's own accent colour
const style *style_get(void);             // the one in effect (dark, neutral until set)
void  style_set(const style *s);
void  style_theme(ux_theme *out);         // the theme in effect, for our ux (the font scale applied, the rows' height from it)
float style_bar(void);                    // the top bar's height in effect (points)
bool  style_save(const style *s, const char *path);
bool  style_load(style *s, const char *path, const char *section);   // false: no file, or no such section (s untouched)
// any section of the ini: its lines (blank ones and ; comments skipped), and written over (the rest kept)
int   ini_read(const char *path, const char *section, char (*lines)[1024], int max);
extern bool ini_kept;                     // nothing written (an editor with no window, an assistant's: the settings are the user's)
bool  ini_write(const char *path, const char *section, const char *const *lines, int n);
// a path as the ini keeps it: relative to the ini's folder when it's under it ("games/Asteroids"), else whole with
// '/' and a drive as "/c/..." (C:\sdk\plugins: /c/sdk/plugins), so Linux and macOS read it too; and back: whole,
// '/' separators ("/c/..." a drive again on Windows). Old whole paths ("C:/prj/...") read as they are.
void  ini_path_store(const char *ini, const char *path, char *out, size_t cap);
void  ini_path_load(const char *ini, const char *stored, char *out, size_t cap);
// the screen: a window while *open (drawn last: over everything). Changes show at once; Save writes them to path,
// Cancel (or Esc, or the x) puts back what was there when it opened. True on the frame it saved.
bool  style_screen(ux *x, bool *open, const char *path);
