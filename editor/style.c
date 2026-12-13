// style.c: the editor's look (see style.h): our theme (ux_theme), its modes and accents, the file, the screen.
#include "style.h"
#include <SDL3/SDL.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// the tokens' names in the file (color.<name> = #rrggbbaa), and the ones the file had before (CUI's), read too
static const char *const token_names[UX_TOKENS] = {
    "background", "surface", "raised", "field", "text", "text_secondary", "text_muted", "border", "border_subtle",
    "accent", "accent_subtle", "accent_foreground", "success", "warning", "danger", "hover", "active", "focus",
    "axis_x", "axis_y", "axis_z", "dirty",
};
static const struct { const char *name; int token; } old_names[] = {
    { "surface_raised", UX_RAISED }, { "surface_muted", UX_FIELD }, { "foreground", UX_TEXT }, { "focus_ring", UX_FOCUS },
};
const char *const style_accents[STYLE_ACCENTS] = { "neutral", "violet", "blue", "green", "amber", "orange", "coral", "rose" };

// the colours by mode (light, dark): the bases, then each accent's accent, its subtle one, what's on it, the focus ring
static const ui2d_color base[2][18] = {
    { { 255, 255, 255, 255 }, { 255, 255, 255, 255 }, { 255, 255, 255, 255 }, { 248, 248, 248, 255 }, { 11, 11, 11, 255 }, { 88, 88, 88, 255 },
      { 118, 118, 118, 255 }, { 227, 227, 227, 255 }, { 240, 240, 240, 255 }, { 53, 53, 53, 255 }, { 53, 53, 53, 26 }, { 255, 255, 255, 255 },
      { 0, 119, 77, 255 }, { 159, 98, 2, 255 }, { 201, 48, 45, 255 }, { 11, 11, 11, 13 }, { 11, 11, 11, 19 }, { 31, 125, 207, 230 } },
    { { 18, 18, 18, 255 }, { 24, 24, 24, 255 }, { 31, 31, 31, 255 }, { 36, 36, 36, 255 }, { 242, 242, 242, 255 }, { 180, 180, 180, 255 },
      { 140, 140, 140, 255 }, { 43, 43, 43, 255 }, { 34, 34, 34, 255 }, { 190, 190, 190, 255 }, { 190, 190, 190, 33 }, { 18, 18, 18, 255 },
      { 85, 214, 159, 255 }, { 242, 189, 104, 255 }, { 242, 113, 108, 255 }, { 242, 242, 242, 13 }, { 242, 242, 242, 19 }, { 85, 173, 255, 230 } },
};
static const ui2d_color accents[2][STYLE_ACCENTS][4] = {
    { { { 53, 53, 53, 255 }, { 53, 53, 53, 26 }, { 255, 255, 255, 255 }, { 31, 125, 207, 230 } },
      { { 119, 71, 255, 255 }, { 119, 71, 255, 33 }, { 255, 255, 255, 255 }, { 173, 163, 255, 255 } },
      { { 5, 98, 239, 255 }, { 5, 98, 239, 31 }, { 255, 255, 255, 255 }, { 128, 174, 252, 255 } },
      { { 0, 134, 75, 255 }, { 0, 134, 75, 33 }, { 255, 255, 255, 255 }, { 136, 188, 153, 255 } },
      { { 243, 173, 32, 255 }, { 243, 173, 32, 41 }, { 32, 25, 13, 255 }, { 250, 211, 152, 255 } },
      { { 194, 83, 0, 255 }, { 194, 83, 0, 33 }, { 255, 255, 255, 255 }, { 227, 162, 131, 255 } },
      { { 209, 64, 58, 255 }, { 209, 64, 58, 36 }, { 255, 255, 255, 255 }, { 238, 155, 146, 255 } },
      { { 210, 50, 134, 255 }, { 210, 50, 134, 36 }, { 255, 255, 255, 255 }, { 238, 150, 187, 255 } } },
    { { { 190, 190, 190, 255 }, { 190, 190, 190, 33 }, { 18, 18, 18, 255 }, { 85, 173, 255, 230 } },
      { { 167, 139, 255, 255 }, { 119, 71, 255, 56 }, { 21, 16, 43, 255 }, { 109, 94, 163, 255 } },
      { { 107, 163, 255, 255 }, { 5, 98, 239, 56 }, { 11, 21, 38, 255 }, { 74, 108, 163, 255 } },
      { { 83, 220, 166, 255 }, { 0, 134, 75, 51 }, { 16, 32, 22, 255 }, { 64, 142, 109, 255 } },
      { { 255, 203, 98, 255 }, { 243, 173, 32, 51 }, { 32, 25, 13, 255 }, { 163, 132, 71, 255 } },
      { { 255, 173, 94, 255 }, { 194, 83, 0, 51 }, { 23, 19, 15, 255 }, { 163, 114, 68, 255 } },
      { { 255, 147, 134, 255 }, { 209, 64, 58, 51 }, { 33, 17, 15, 255 }, { 163, 98, 90, 255 } },
      { { 255, 139, 197, 255 }, { 210, 50, 134, 51 }, { 37, 15, 27, 255 }, { 163, 94, 128, 255 } } },
};

void style_defaults(style *s, int mode, int accent) {
    if (mode != 0) mode = 1;
    if (accent < 0 || accent >= STYLE_ACCENTS) accent = 0;
    memset(s, 0, sizeof *s);
    s->mode = mode; s->accent = accent; s->font_scale = 1;
    ux_theme_default(&s->th);             // (the numbers, and the colours ux has for the axes and changes)
    for (int i = 0; i < 18; i++) s->th.c[i] = base[mode][i];
    s->th.c[UX_ACCENT] = accents[mode][accent][0];
    s->th.c[UX_ACCENT_SUBTLE] = accents[mode][accent][1];
    s->th.c[UX_ACCENT_FG] = accents[mode][accent][2];
    s->th.c[UX_FOCUS] = accents[mode][accent][3];
    s->th.text = 13; s->th.text_sm = 12;
}

static style cur;
static bool cur_set;
const style *style_get(void) { if (!cur_set) { style_defaults(&cur, 1, 0); cur_set = true; } return &cur; }
void style_set(const style *s) { cur = *s; cur_set = true; }
void style_theme(ux_theme *out) {
    const style *s = style_get();
    *out = s->th;
    float fs = s->font_scale > 0 ? s->font_scale : 1;
    out->text = s->th.text * fs;
    out->text_sm = s->th.text_sm * fs;
    out->row = SDL_max(22.0f, SDL_roundf(out->text * 1.85f));
}

// the numbers, by name: one table for the file and the screen
typedef struct style__num { const char *key, *label; size_t at; float min, max, step; } style__num;
#define N(f, label, mn, mx, st) { #f, label, offsetof(ux_theme, f), mn, mx, st }
static const style__num nums[] = {
    N(text, "Text", 8, 24, 0.5f), N(text_sm, "Text small", 7, 22, 0.5f),
    N(radius, "Corner radius", 0, 16, 0.5f), N(gap, "Gap between rows", 0, 12, 0.5f), N(pad, "Panels' padding", 0, 24, 0.5f),
    N(label, "Labels' column (a share)", 0.15f, 0.7f, 0.01f), N(motion, "Motion (0 = none)", 0, 4, 0.05f),
};
enum { NUMS = sizeof nums / sizeof nums[0], MOTION = NUMS - 1 };
#define NUM(t, i) ((float *)((char *)(t) + nums[i].at))

// ---- the file: an ini, the style in its [theme] section: key = value, a line each; unknown keys are skipped,
// missing ones keep the defaults. Saving rewrites [theme] only: the file's other sections are kept as they are.

static bool section_of(const char *line, char *name, size_t cap) {
    while (*line == ' ' || *line == '\t') line++;
    if (*line != '[') return false;
    const char *e = strchr(line, ']');
    if (!e) return false;
    size_t n = (size_t)(e - line - 1);
    if (n >= cap) n = cap - 1;
    memcpy(name, line + 1, n);
    name[n] = 0;
    return true;
}

bool style_save(const style *s, const char *path) {
    char lines[64][1024];
    const char *p[64];
    int n = 0;
    snprintf(lines[n++], sizeof lines[0], "; replay2's editor style (the Style screen writes it)");
    snprintf(lines[n++], sizeof lines[0], "mode = %s", s->mode ? "dark" : "light");
    snprintf(lines[n++], sizeof lines[0], "accent = %s", style_accents[s->accent]);
    snprintf(lines[n++], sizeof lines[0], "font_scale = %g", s->font_scale);
    for (int i = 0; i < NUMS; i++) snprintf(lines[n++], sizeof lines[0], "%s = %g", nums[i].key, *NUM(&s->th, i));
    for (int i = 0; i < UX_TOKENS; i++) {
        ui2d_color c = s->th.c[i];
        snprintf(lines[n++], sizeof lines[0], "color.%s = #%02x%02x%02x%02x", token_names[i], c.r, c.g, c.b, c.a);
    }
    for (int i = 0; i < n; i++) p[i] = lines[i];
    return ini_write(path, "theme", p, n);
}

static bool hex_color(const char *v, ui2d_color *c) {
    unsigned r, g, b, a = 255;
    int n = sscanf(v, "#%2x%2x%2x%2x", &r, &g, &b, &a);
    if (n < 3) return false;
    *c = (ui2d_color){ (uint8_t)r, (uint8_t)g, (uint8_t)b, (uint8_t)a };
    return true;
}
bool style_load(style *out, const char *path, const char *section) {
    char lines[256][1024];
    int n = ini_read(path, section ? section : "theme", lines, 256);
    if (n <= 0) return false;
    style s;
    int mode = 1, accent = 0;             // mode and accent first: the defaults they make are what the rest changes
    char key[96], val[128];
    for (int i = 0; i < n; i++) {
        if (sscanf(lines[i], " %95[^= ] = %127[^\r\n]", key, val) != 2) continue;
        if (!strcmp(key, "mode")) mode = strcmp(val, "light") != 0;
        if (!strcmp(key, "accent")) for (int a = 0; a < STYLE_ACCENTS; a++) if (!strcmp(val, style_accents[a])) accent = a;
    }
    style_defaults(&s, mode, accent);
    for (int i = 0; i < n; i++) {
        if (sscanf(lines[i], " %95[^= ] = %127[^\r\n]", key, val) != 2) continue;
        if (!strcmp(key, "font_scale")) s.font_scale = (float)atof(val);
        if (!strcmp(key, "text_body")) s.th.text = (float)atof(val);   // (CUI's name for it, before)
        for (int k = 0; k < NUMS; k++) if (!strcmp(key, nums[k].key)) *NUM(&s.th, k) = (float)atof(val);
        if (!strncmp(key, "color.", 6)) {
            for (int t = 0; t < UX_TOKENS; t++) if (!strcmp(key + 6, token_names[t])) hex_color(val, &s.th.c[t]);
            for (size_t t = 0; t < sizeof old_names / sizeof old_names[0]; t++) if (!strcmp(key + 6, old_names[t].name)) hex_color(val, &s.th.c[old_names[t].token]);
        }
    }
    *out = s;
    return true;
}

// ---- presets: the defaults for the current mode and accent, then changed ------------------------------
static const char *const presets[] = { "Default", "Compact", "Comfortable", "Square", "Still (no motion)" };
enum { PRESETS = sizeof presets / sizeof presets[0] };
static void preset(style *s, int which) {
    style d;
    style_defaults(&d, s->mode, s->accent);
    if (which <= 2) *s = d;
    ux_theme *t = &s->th;
    switch (which) {
    case 1: t->text = 12; t->text_sm = 11; t->pad = 6; t->gap = 1; t->radius = 3; break;
    case 2: t->text = 14; t->text_sm = 12.5f; t->pad = 11; t->gap = 4; t->radius = 6; break;
    case 3: t->radius = 0; break;
    case 4: t->motion = 0; break;
    default: break;
    }
}

// ---- the screen: a window on our widgets (editor/ux) ------------------------------------------------------------

bool style_screen(ux *x, bool *open, const char *path) {
    static bool was_open, saved;
    static style before;
    static bool g[4] = { true, true, true, false };
    if (*open && !was_open) { before = *style_get(); saved = false; }
    if (!*open) {
        if (was_open && !saved) style_set(&before);   // closed without Save (Esc, the x): as it was
        was_open = false;
        return false;
    }
    was_open = true;
    style s = *style_get();
    bool changed = false, wrote = false;
    if (ux_window_begin(x, "style", "Style", open, 520, 0)) {
        ux_text(x, "The editor's look. Changes show at once.", UX_REGULAR, 0, UX_TEXT3);
        ux_space(x, 4);
        if (ux_group_begin(x, "Theme", &g[0])) {
            static const char *const modes[2] = { "Light", "Dark" };
            int mode = s.mode, accent = s.accent;
            bool m = ux_prop_enum(x, "Mode", modes, 2, &mode);
            bool a = ux_prop_enum(x, "Accent", style_accents, STYLE_ACCENTS, &accent);
            if (m || a) {                 // new colours for the new mode or accent; the numbers are kept
                style d;
                style_defaults(&d, mode, accent);
                memcpy(s.th.c, d.th.c, sizeof d.th.c);
                s.mode = mode; s.accent = accent;
                changed = true;
            }
            ux_group_end(x);
        }
        if (ux_group_begin(x, "Sizes and text", &g[1])) {
            changed |= ux_prop_num(x, "Font scale", &s.font_scale, 0.5f, 2.5f, 0.05f);
            for (int i = 0; i < MOTION; i++) changed |= ux_prop_num(x, nums[i].label, NUM(&s.th, i), nums[i].min, nums[i].max, nums[i].step);
            ux_group_end(x);
        }
        if (ux_group_begin(x, "Motion", &g[2])) {
            changed |= ux_prop_num(x, nums[MOTION].label, NUM(&s.th, MOTION), nums[MOTION].min, nums[MOTION].max, nums[MOTION].step);
            ux_group_end(x);
        }
        if (ux_group_begin(x, "Colors", &g[3])) {
            for (int i = 0; i < UX_TOKENS; i++) changed |= ux_prop_color(x, token_names[i], (uint8_t *)&s.th.c[i]);
            ux_group_end(x);
        }
        // the footer: Save, Cancel (from the right), Preset (a menu over it)
        if (ux_window_button(x, "Save", UX_ICON_CHECK, true)) {
            bool ok = style_save(&s, path);
            SDL_Log(ok ? "style: saved %s" : "style: could not write %s", path);
            if (ok) { saved = wrote = true; *open = false; }
        }
        if (ux_window_button(x, "Cancel", NULL, false)) { style_set(&before); s = before; saved = true; *open = false; }
        ui2d_rect rest = ux_window_footer(x);
        ui2d_rect pb = { rest.x, rest.y, ux_button_w(x, UX_ICON_PALETTE, "Preset"), rest.h };
        if (ux_button_in(x, pb, "preset", UX_ICON_PALETTE, "Preset", UX_TEXT, false, true))
            ux_menu_open_at(x, "presets", (ui2d_vec2){ pb.x, pb.y - (PRESETS + 3) * 22 - 14 }, 220);
        if (ux_menu_begin(x, "presets")) {
            for (int i = 0; i < PRESETS; i++) if (ux_menu_item(x, presets[i], NULL)) { preset(&s, i); changed = true; }
            ux_menu_separator(x);
            if (ux_menu_item(x, "Saved (the file)", NULL)) {
                if (style_load(&s, path, "theme")) changed = true;
                else SDL_Log("style: no [theme] in %s yet", path);
            }
            if (ux_menu_item(x, "As it was (on opening)", NULL)) { s = before; changed = true; }
            ux_menu_end(x);
        }
        ux_window_end(x);
    }
    if (changed && *open) style_set(&s);
    return wrote;
}

// ---- any section ----------------------------------------------------------------------------------------------

int ini_read(const char *path, const char *section, char (*lines)[1024], int max) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char line[1024], sec[64];
    bool in = false;
    int n = 0;
    while (n < max && fgets(line, sizeof line, f)) {
        if (section_of(line, sec, sizeof sec)) { in = !strcmp(sec, section); continue; }
        if (!in) continue;
        size_t k = strlen(line);
        while (k && (line[k - 1] == '\n' || line[k - 1] == '\r')) line[--k] = 0;
        const char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == ';' || *p == '#') continue;
        SDL_strlcpy(lines[n++], p, sizeof lines[0]);
    }
    fclose(f);
    return n;
}

bool ini_write(const char *path, const char *section, const char *const *lines, int n) {
    char *rest = NULL;                    // the rest of the file, kept
    size_t nrest = 0;
    FILE *old = fopen(path, "rb");
    if (old) {
        char line[1024], sec[64];
        bool in = false;
        while (fgets(line, sizeof line, old)) {
            if (section_of(line, sec, sizeof sec)) in = !strcmp(sec, section);
            if (in) continue;
            size_t k = strlen(line);
            bool nl = k && line[k - 1] == '\n';
            char *r = realloc(rest, nrest + k + 2);
            if (!r) break;
            rest = r;
            memcpy(rest + nrest, line, k);
            nrest += k;
            if (!nl) rest[nrest++] = '\n';
        }
        fclose(old);
    }
    while (nrest >= 2 && rest[nrest - 1] == '\n' && rest[nrest - 2] == '\n') nrest--;   // (one blank line between)
    FILE *f = fopen(path, "wb");
    if (!f) { free(rest); return false; }
    if (nrest) { fwrite(rest, 1, nrest, f); fputc('\n', f); }
    free(rest);
    fprintf(f, "[%s]\n", section);
    for (int i = 0; i < n; i++) fprintf(f, "%s\n", lines[i]);
    return fclose(f) == 0;
}

// (this file's macros end with it: Replay2 builds as one translation unit, replay.c)
#undef N
#undef NUM
