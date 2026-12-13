// strings.c: the editor's words from editor/strings.csv (strings.h)
#include "strings.h"
#include <SDL3/SDL.h>
#include <string.h>

#define STR__LANGS 16
static struct {
    char *text;                           // the file, its |s and newlines made NULs
    char *lang[STR__LANGS]; int nlang;    // its columns after ID and Comment (EN, ES...)
    struct { const char *id; const char *col[STR__LANGS]; unsigned hash; } *row; int nrow;
    int cur;                              // the language shown: a column (0: EN)
} STR;

static unsigned str__hash(const char *s) { unsigned h = 2166136261u; while (*s) h = (h ^ (unsigned char)*s++) * 16777619u; return h; }

bool strings_load(const char *path) {
    size_t len = 0;
    char *t = SDL_LoadFile(path, &len);
    if (!t) return false;
    SDL_free(STR.text); SDL_free(STR.row);
    memset(&STR, 0, sizeof STR);
    STR.text = t;
    int cap = 0;
    bool head = true;
    for (char *line = t; line && *line; ) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        size_t n = strlen(line);
        if (n && line[n - 1] == '\r') line[n - 1] = 0;
        char *cell[2 + STR__LANGS]; int nc = 0;
        for (char *c = line; nc < 2 + STR__LANGS; ) {
            cell[nc++] = c;
            char *bar = strchr(c, '|');   // (cells: | between them)
            if (!bar) break;
            *bar = 0; c = bar + 1;
        }
        if (line[0] && line[0] != '#') {
            if (head) {                   // ID, Comment, then the languages
                for (int i = 2; i < nc && STR.nlang < STR__LANGS; i++) STR.lang[STR.nlang++] = cell[i];
                head = false;
            } else if (nc >= 3 && cell[0][0]) {
                if (STR.nrow == cap) { cap = cap ? cap * 2 : 256; STR.row = SDL_realloc(STR.row, sizeof *STR.row * (size_t)cap); }
                STR.row[STR.nrow].id = cell[0];
                STR.row[STR.nrow].hash = str__hash(cell[0]);
                for (int i = 0; i < STR__LANGS; i++) STR.row[STR.nrow].col[i] = i + 2 < nc ? cell[i + 2] : "";
                STR.nrow++;
            }
        }
        line = nl ? nl + 1 : NULL;
    }
    SDL_Log("strings: %s, %d strings, %d languages", path, STR.nrow, STR.nlang);
    return true;
}
int strings_langs(const char **names, int max) {
    if (!STR.nlang) { if (max > 0) names[0] = "EN"; return 1; }
    int n = STR.nlang < max ? STR.nlang : max;
    for (int i = 0; i < n; i++) names[i] = STR.lang[i];
    return n;
}
const char *strings_lang(void) { return STR.nlang ? STR.lang[STR.cur] : "EN"; }
bool strings_set_lang(const char *name) {
    if (!name || !*name) {                // (none chosen: the system's, if the file has it)
        int n = 0;
        SDL_Locale **l = SDL_GetPreferredLocales(&n);
        for (int k = 0; l && k < n; k++) for (int i = 0; i < STR.nlang; i++) if (!SDL_strcasecmp(STR.lang[i], l[k]->language)) { STR.cur = i; SDL_free(l); return true; }
        SDL_free(l);
        STR.cur = 0;
        return true;
    }
    for (int i = 0; i < STR.nlang; i++) if (!SDL_strcasecmp(STR.lang[i], name)) { STR.cur = i; return true; }
    STR.cur = 0;
    return false;
}
const char *TR(const char *id, const char *en) {
    if (!STR.nrow) return en;
    unsigned h = str__hash(id);
    for (int i = 0; i < STR.nrow; i++)
        if (STR.row[i].hash == h && !strcmp(STR.row[i].id, id)) {
            const char *t = STR.row[i].col[STR.cur];
            return t && *t ? t : en;
        }
    return en;
}
#undef STR__LANGS
