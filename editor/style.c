// style.c: the editor's look (see style.h): our theme (ux_theme), its modes and accents, the file, the screen.
#include "style.h"
#include "ux/ux_dock.h"
#include "strings.h"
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

static ui2d_color mixc(ui2d_color a, ui2d_color b, float k) {
    return (ui2d_color){ (uint8_t)(a.r + (b.r - a.r) * k), (uint8_t)(a.g + (b.g - a.g) * k), (uint8_t)(a.b + (b.b - a.b) * k), (uint8_t)(a.a + (b.a - a.a) * k) };
}
void style_defaults_custom(style *s, int mode, ui2d_color c) {   // (its subtle one see-through, what's on it black or white by its lightness, its focus ring toward the background)
    style_defaults(s, mode, 0);
    c.a = 255;
    s->accent = STYLE_CUSTOM; s->custom = c;
    float lum = (0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b) / 255;
    s->th.c[UX_ACCENT] = c;
    s->th.c[UX_ACCENT_SUBTLE] = (ui2d_color){ c.r, c.g, c.b, (uint8_t)(mode ? 56 : 33) };
    s->th.c[UX_ACCENT_FG] = lum > 0.55f ? (ui2d_color){ 18, 18, 18, 255 } : (ui2d_color){ 255, 255, 255, 255 };
    s->th.c[UX_FOCUS] = mixc(c, s->th.c[UX_BG], mode ? 0.35f : 0.4f);
}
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
    s->row_k = 1.85f; s->row_min = 22; s->bar = 42;
    s->lang[0] = 0;                       // (the system's)
}

static style cur;
static bool cur_set;
const style *style_get(void) { if (!cur_set) { style_defaults(&cur, 1, 0); cur_set = true; } return &cur; }
void style_set(const style *s) { cur = *s; cur_set = true; strings_set_lang(s->lang); ux_dock_set_pin_look(s->pin_look); }
void style_theme(ux_theme *out) {
    const style *s = style_get();
    *out = s->th;
    float fs = s->font_scale > 0 ? s->font_scale : 1;
    out->text = s->th.text * fs;
    out->text_sm = s->th.text_sm * fs;
    float k = s->row_k > 0 ? s->row_k : 1.85f, mn = s->row_min > 0 ? s->row_min : 22;
    out->row = SDL_max(mn, SDL_roundf(out->text * k));
}
float style_bar(void) { const style *s = style_get(); return s->bar >= 24 ? s->bar : 42; }

// the numbers, by name: one table for the file and the screen
typedef struct style__num { const char *key, *label; size_t at; float min, max, step; } style__num;
#define N(f, label, mn, mx, st) { #f, label, offsetof(style, th.f), mn, mx, st }
#define NS(f, label, mn, mx, st) { #f, label, offsetof(style, f), mn, mx, st }
static const style__num nums[] = {
    N(text, "Text", 8, 24, 0.5f), N(text_sm, "Text small", 7, 22, 0.5f),
    N(radius, "Corner radius", 0, 16, 0.5f), N(gap, "Gap between rows", -4, 12, 0.5f), N(pad, "Panels' padding", 0, 24, 0.5f),
    NS(row_k, "Rows' height (x the text)", 1.1f, 3, 0.05f), NS(row_min, "Rows' least height", 12, 40, 1), NS(bar, "Top bar's height", 24, 64, 1),
    N(label, "Labels' column (a share)", 0.15f, 0.7f, 0.01f), N(motion, "Motion's length", 0.05f, 4, 0.05f),
};
#undef NS
enum { NUMS = sizeof nums / sizeof nums[0], MOTION = NUMS - 1 };
#define NUM(st, i) ((float *)((char *)(st) + nums[i].at))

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
    snprintf(lines[n++], sizeof lines[0], "accent = %s", s->accent == STYLE_CUSTOM ? "custom" : style_accents[s->accent]);
    snprintf(lines[n++], sizeof lines[0], "accent_custom = #%02x%02x%02x", s->custom.r, s->custom.g, s->custom.b);
    snprintf(lines[n++], sizeof lines[0], "font_scale = %g", s->font_scale);
    if (s->lang[0]) snprintf(lines[n++], sizeof lines[0], "lang = %s", s->lang);
    snprintf(lines[n++], sizeof lines[0], "pin_look = %d", s->pin_look);
    for (int i = 0; i < NUMS; i++) snprintf(lines[n++], sizeof lines[0], "%s = %g", nums[i].key, *NUM(s, i));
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
    ui2d_color custom = { 255, 120, 60, 255 };
    char key[96], val[128];
    for (int i = 0; i < n; i++) {
        if (sscanf(lines[i], " %95[^= ] = %127[^\r\n]", key, val) != 2) continue;
        if (!strcmp(key, "mode")) mode = strcmp(val, "light") != 0;
        if (!strcmp(key, "accent")) { for (int a = 0; a < STYLE_ACCENTS; a++) if (!strcmp(val, style_accents[a])) accent = a; if (!strcmp(val, "custom")) accent = STYLE_CUSTOM; }
        if (!strcmp(key, "accent_custom")) hex_color(val, &custom);
    }
    if (accent == STYLE_CUSTOM) style_defaults_custom(&s, mode, custom);
    else { style_defaults(&s, mode, accent); s.custom = custom; }
    for (int i = 0; i < n; i++) {
        if (sscanf(lines[i], " %95[^= ] = %127[^\r\n]", key, val) != 2) continue;
        if (!strcmp(key, "font_scale")) s.font_scale = (float)atof(val);
        if (!strcmp(key, "lang")) SDL_strlcpy(s.lang, val, sizeof s.lang);
        if (!strcmp(key, "pin_look")) s.pin_look = atoi(val);
        if (!strcmp(key, "text_body")) s.th.text = (float)atof(val);   // (CUI's name for it, before)
        for (int k = 0; k < NUMS; k++) if (!strcmp(key, nums[k].key)) *NUM(&s, k) = (float)atof(val);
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
    case 1: t->text = 12; t->text_sm = 11; t->pad = 6; t->gap = 1; t->radius = 3; s->row_k = 1.6f; s->row_min = 18; s->bar = 34; break;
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
    static bool gallery;                  // (Widgets: every widget, live, in its own window; Style again when closed)
    if (gallery && *open) { ux_gallery(x, &gallery); return false; }
    if (ux_window_begin(x, "style", TR("STYLE_TITLE", "Style"), open, 520, 0)) {
        ux_text(x, "The editor's look. Changes show at once.", UX_REGULAR, 0, UX_TEXT3);
        ux_space(x, 4);
        if (ux_group_begin(x, "Theme", &g[0])) {
            static const char *const modes[2] = { "Light", "Dark" };
            int mode = s.mode, accent = s.accent;
            bool m = ux_prop_enum(x, "Mode", modes, 2, &mode);
            static const char *names[STYLE_ACCENTS + 1];
            ui2d_color sw[STYLE_ACCENTS + 1];
            if (!s.custom.a) s.custom = (ui2d_color){ 255, 120, 60, 255 };
            for (int i = 0; i < STYLE_ACCENTS; i++) { sw[i] = accents[mode][i][0]; names[i] = style_accents[i]; }
            sw[STYLE_CUSTOM] = s.custom; names[STYLE_CUSTOM] = "custom";   // (the user's own: the last one)
            bool a = ux_prop_swatches(x, "Accent", names, sw, STYLE_ACCENTS + 1, &accent);
            uint8_t cc[4] = { s.custom.r, s.custom.g, s.custom.b, 255 };
            if (ux_prop_color(x, "Custom accent", cc)) {   // (picked: it's the accent)
                s.custom = (ui2d_color){ cc[0], cc[1], cc[2], 255 };
                accent = STYLE_CUSTOM; a = true;
            }
            const char *langs[16];        // (the editor's language: strings.csv's columns)
            int nl = strings_langs(langs, 16), li = 0;
            for (int i = 0; i < nl; i++) if (!SDL_strcasecmp(langs[i], strings_lang())) li = i;
            if (ux_prop_enum(x, TR("LANGUAGE", "Language"), langs, nl, &li)) { SDL_strlcpy(s.lang, langs[li], sizeof s.lang); changed = true; }
            {                             // (the panels' pins: a pair each, pinned and unpinned; a click: that one)
                const ux_theme *t = ux_get_theme(x);
                ui2d_rect f = ux_prop_field(x, "Panel pin");   // (laid out as the rows above it)
                for (int k = 0; k < UX_DOCK_PIN_LOOKS; k++) {
                    float cw = SDL_min(44, (f.w + 2) / UX_DOCK_PIN_LOOKS - 2);
                    ui2d_rect c = { f.x + k * (cw + 2), f.y, cw, f.h };
                    if (c.x + c.w > f.x + f.w + 1) break;
                    char id[16];
                    SDL_snprintf(id, sizeof id, "pinlook%d", k);
                    ux_canvas_io io = ux_canvas(x, c, id);
                    bool on = s.pin_look == k;
                    if (io.clicked && io.button == 0 && !on) { s.pin_look = k; changed = true; }
                    if (on || io.hovered) ui2d_rect_fill(ux_ui2d(x), c, t->radius, on ? t->c[UX_ACCENT_SUBTLE] : t->c[UX_HOVER]);
                    ux_dock_draw_pin(x, (ui2d_rect){ c.x, c.y, c.w / 2, c.h }, k, false, t->c[UX_TEXT]);
                    ux_dock_draw_pin(x, (ui2d_rect){ c.x + c.w / 2, c.y, c.w / 2, c.h }, k, true, t->c[UX_TEXT2]);
                    if (io.hovered) ux_set_mouse_look(x, UX_CURSOR_HAND);
                }
            }
            if (m || a) {                 // new colours for the new mode or accent; the numbers are kept
                style d;
                if (accent == STYLE_CUSTOM) style_defaults_custom(&d, mode, s.custom);
                else style_defaults(&d, mode, accent);
                memcpy(s.th.c, d.th.c, sizeof d.th.c);
                s.mode = mode; s.accent = accent;
                changed = true;
            }
            ux_group_end(x);
        }
        if (ux_group_begin(x, "Sizes and text", &g[1])) {
            changed |= ux_prop_slider(x, "Font scale", &s.font_scale, 0.5f, 2.5f, 0.05f);
            for (int i = 0; i < MOTION; i++) changed |= ux_prop_slider(x, nums[i].label, NUM(&s, i), nums[i].min, nums[i].max, nums[i].step);
            ux_group_end(x);
        }
        if (ux_group_begin(x, "Motion", &g[2])) {   // (on or off; on: how long things take to move)
            static float last_motion = 1;
            bool on = s.th.motion > 0;
            if (ux_prop_bool(x, "Animations", &on)) { if (on) s.th.motion = last_motion > 0 ? last_motion : 1; else { last_motion = s.th.motion; s.th.motion = 0; } changed = true; }
            if (on) changed |= ux_prop_slider(x, nums[MOTION].label, NUM(&s, MOTION), nums[MOTION].min, nums[MOTION].max, nums[MOTION].step);
            ux_group_end(x);
        }
        if (ux_group_begin(x, "Colors", &g[3])) {
            for (int i = 0; i < UX_TOKENS; i++) changed |= ux_prop_color(x, token_names[i], (uint8_t *)&s.th.c[i]);
            ux_group_end(x);
        }
        // the footer: Save, Cancel (from the right), Preset (a menu over it)
        if (ux_window_button(x, TR("SAVE", "Save"), UX_ICON_CHECK, true)) {
            bool ok = style_save(&s, path);
            SDL_Log(ok ? "style: saved %s" : "style: could not write %s", path);
            if (ok) { saved = wrote = true; *open = false; }
        }
        if (ux_window_button(x, TR("CANCEL", "Cancel"), NULL, false)) { style_set(&before); s = before; saved = true; *open = false; }
        ui2d_rect rest = ux_window_footer(x);
        ui2d_rect pb = { rest.x, rest.y, ux_button_w(x, UX_ICON_PALETTE, "Preset"), rest.h };
        ui2d_rect wb = { pb.x + pb.w + 6, rest.y, ux_button_w(x, UX_ICON_LAYOUT_DASHBOARD, "View widgets"), rest.h };
        if (ux_button_in(x, wb, "gallery", UX_ICON_LAYOUT_DASHBOARD, "View widgets", UX_TEXT, false, true)) gallery = true;
        ux_tip(x, wb, "gallery_tip", "Every widget, live, to see and try (the style's changes show there too)");
        if (ux_button_in(x, pb, "preset", UX_ICON_PALETTE, "Preset", UX_TEXT, false, true))
            ux_menu_open_at(x, "presets", (ui2d_vec2){ pb.x, pb.y - (PRESETS + 3) * 22 - 14 }, 220);
        if (ux_menu_begin(x, "presets")) {
            for (int i = 0; i < PRESETS; i++) if (ux_menu_item(x, presets[i], NULL)) { preset(&s, i); changed = true; }
            ux_menu_separator(x);
            if (ux_menu_item(x, TR("STYLE_SAVED", "Saved (the file)"), NULL)) {
                if (style_load(&s, path, "theme")) changed = true;
                else SDL_Log("style: no [theme] in %s yet", path);
            }
            if (ux_menu_item(x, TR("STYLE_AS_WAS", "As it was (on opening)"), NULL)) { s = before; changed = true; }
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

bool ini_kept = false;
bool ini_write(const char *path, const char *section, const char *const *lines, int n) {
    if (ini_kept) return true;
    char *rest = NULL;                    // the rest of the file, kept (read whole: some lines are long, [thumbnails])
    size_t nrest = 0, size = 0;
    char *old = SDL_LoadFile(path, &size);
    if (old) {
        rest = malloc(size + 2);
        char sec[64];
        bool in = false;
        for (char *l = old; rest && l && *l; ) {
            char *e = strchr(l, '\n');
            size_t k = e ? (size_t)(e - l) + 1 : strlen(l);
            char save = l[k - (e ? 1 : 0)];   // (section_of reads one line: cut it there)
            if (e) *e = 0;
            bool is_sec = section_of(l, sec, sizeof sec);
            if (e) *e = save;
            if (is_sec) in = !strcmp(sec, section);
            if (!in) { memcpy(rest + nrest, l, k); nrest += k; if (!e) rest[nrest++] = '\n'; }
            l = e ? e + 1 : NULL;
        }
        SDL_free(old);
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

// ---- paths in the ini: relative to its folder where they can be (see style.h) ------------------------------------

static void ini__abs(const char *path, char *out, size_t cap) {   // whole, '/' separators, no "//", no "./", no trailing '/'
    char tmp[2048];
    bool abs = path[0] == '/' || path[0] == '\\' || (path[0] && path[1] == ':');
    if (abs) SDL_strlcpy(tmp, path, sizeof tmp);
    else {
        char *cwd = SDL_GetCurrentDirectory();
        SDL_snprintf(tmp, sizeof tmp, "%s%s", cwd ? cwd : "", path);
        SDL_free(cwd);
    }
    size_t o = 0;
    for (const char *p = tmp; *p && o + 1 < cap; p++) {
        char c = *p == '\\' ? '/' : *p;
        if (c == '/' && o && out[o - 1] == '/') continue;
        if (c == '.' && o && out[o - 1] == '/' && (p[1] == '/' || p[1] == '\\' || !p[1])) { p += p[1] != 0; continue; }   // ("/./": "/")
        out[o++] = c;
    }
    while (o > 1 && out[o - 1] == '/' && !(o == 3 && out[1] == ':')) o--;
    out[o] = 0;
}
static void ini__base(const char *ini, char *out, size_t cap) {   // the ini's folder, whole
    ini__abs(ini, out, cap);
    char *s = strrchr(out, '/');
    if (s) s[1] = 0;                      // (its '/' kept)
}
static bool ini__same(char a, char b) {
#ifdef _WIN32
    if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
#endif
    return a == b;
}
void ini_path_store(const char *ini, const char *path, char *out, size_t cap) {
    if (!cap) return;
    out[0] = 0;
    if (!path || !path[0]) return;
    char base[2048], full[2048];
    ini__base(ini ? ini : "", base, sizeof base);
    ini__abs(path, full, sizeof full);
    size_t bl = strlen(base), i = 0;
    while (i < bl && full[i] && ini__same(full[i], base[i])) i++;
    if (bl && i == bl) { SDL_strlcpy(out, full + bl, cap); return; }   // (under it: relative)
    if (bl && i == bl - 1 && !full[i]) { SDL_strlcpy(out, ".", cap); return; }   // (the folder itself)
    if (full[0] && full[1] == ':') {      // (a drive: /c/...)
        char d = full[0] >= 'A' && full[0] <= 'Z' ? (char)(full[0] - 'A' + 'a') : full[0];
        SDL_snprintf(out, cap, "/%c%s%s", d, full[2] == '/' ? "" : "/", full + 2);
        return;
    }
    SDL_strlcpy(out, full, cap);
}
void ini_path_load(const char *ini, const char *stored, char *out, size_t cap) {
    if (!cap) return;
    out[0] = 0;
    if (!stored || !stored[0]) return;
    char tmp[2048];
    if (stored[0] == '/' || stored[0] == '\\' || (stored[0] && stored[1] == ':')) {
#ifdef _WIN32
        if (stored[0] == '/' && ((stored[1] >= 'a' && stored[1] <= 'z') || (stored[1] >= 'A' && stored[1] <= 'Z')) && (stored[2] == '/' || !stored[2])) {
            SDL_snprintf(tmp, sizeof tmp, "%c:/%s", stored[1] >= 'a' ? stored[1] - 'a' + 'A' : stored[1], stored[2] ? stored + 3 : "");
            ini__abs(tmp, out, cap);
            return;
        }
#endif
        ini__abs(stored, out, cap);
        return;
    }
    char base[2048];
    ini__base(ini ? ini : "", base, sizeof base);
    SDL_snprintf(tmp, sizeof tmp, "%s%s", base, strcmp(stored, ".") ? stored : "");
    ini__abs(tmp, out, cap);
}
