// value.h: dynamic values (null, bool, number, string, list, object) and JSON5 text, read and written.
// Components without a schema keep one of these (docs/DESIGN.md §6.2), and every component file on disk is
// one value in JSON5 (§6.4).
//
// Reading: JSON5 (comments, unquoted keys, trailing commas, ' or " strings with escapes, hex, +, .5, 5.,
// Infinity, NaN), any value at the top; errors with their line, never a crash; nesting at most 64 deep.
// Writing: canonical, so the same value always gives the same bytes: keys unquoted when they can be,
// strings in "", integers as integers, other numbers as the shortest text that reads back exactly; short
// lists and objects on one line, longer ones one item a line, indented by 2.
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef enum { V_NULL, V_BOOL, V_NUM, V_STR, V_LIST, V_OBJ } value_kind;

typedef struct value value;
struct value {
    value_kind kind;
    bool b;
    double n;
    char *s;                              // V_STR (owned)
    int count, cap;                       // V_LIST, V_OBJ
    value *items;                         // V_LIST, V_OBJ (owned)
    char **keys;                          // V_OBJ: keys[i] names items[i] (owned)
};

value  value_null(void);
value  value_bool(bool b);
value  value_num(double n);
value  value_str(const char *s);
value  value_list(void);
value  value_obj(void);
void   value_free(value *v);              // frees what it owns; *v becomes null
value  value_copy(const value *v);
bool   value_equal(const value *a, const value *b);

value *value_push(value *list, value item);                    // takes item; -> its place
value *value_set(value *obj, const char *key, value item);     // takes item; replaces a key's value
value *value_get(const value *obj, const char *key);           // NULL: none (or not an object)
value *value_insert(value *list, int at, value item);           // takes item; at: its place (past the end: last)
value  value_take(value *v, int at);      // a list's (or an object's) item at: taken out (yours: value_free it)
void   value_del(value *obj, const char *key);                  // a key and its value, gone

// JSON5 text -> *out. false: *out is null and err (if any) says why, as "3: ':' expected"
bool   value_parse(const char *text, value *out, char *err, size_t errcap);
// canonical JSON5 text (malloc'd, NUL-terminated, a newline at the end)
char  *value_write(const value *v);
// a file's old text with now's values put in (malloc'd), its comments and layout kept: the same value: the text
// as it was; an object with the same keys in the same order: only the changed values' text replaced. NULL: it
// doesn't fit (write value_write's text instead)
char  *value_patch(const char *old_text, const value *now);
