// strings.h: the editor's words, translated: editor/strings.csv beside the executable, | between the cells, a line each:
// ID <tab> Comment <tab> EN <tab> ES <tab> ... (its first line names the columns: "ID Comment EN ES ..."). TR(id, en)
// gives the chosen language's text for id, else en (missing file, id or cell: English, as written in the code).
// editor/tools/strings.py gathers the code's TR("ID", "English") calls into the file (translations kept).
#pragma once
#include <stdbool.h>

bool        strings_load(const char *path);   // false: no file (TR gives English)
int         strings_langs(const char **names, int max);   // the languages the file has (EN first): their column names
const char *strings_lang(void);               // the one chosen ("EN" by default)
bool        strings_set_lang(const char *name);   // false: the file hasn't it (English then). "": the system's
const char *TR(const char *id, const char *en);
