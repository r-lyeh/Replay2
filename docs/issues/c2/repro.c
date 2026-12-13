// C² 1.0.3: a program compiled on one thread and run on another loses its call stack (C2_set_debug):
// the script's __c2_dbg_top (and __c2_dbg_hook, __c2_throwing) are bound at link time to the compiling
// thread's C2_TLS host_dbg_top (&host_dbg_top), so frames are pushed into that thread's slot, not the
// running thread's (and into freed memory once that thread has ended: C2_thread_end, or it exited).
// cc -O1 -g -I<c2 dir> repro.c <c2 lib> -lm -ldl -lpthread
#include "c2.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
static const char *bt;
static void probe(void) { bt = C2_backtrace(); }   // (called from inside the script: its call stack)
static const char *src = "void probe(void);\nint f(void) {\n  probe();\n  return 1;\n}\n";
static C2 *build(void) {
    C2 *c = C2_new();
    C2_set_debug(c, 1);
    C2_add_symbol(c, "probe", (void *)probe);
    const char *e = C2_compile(c, "script.c", src);
    if (*e) printf("compile: %s\n", e);
    return c;
}
static C2 *made;
static void *on_thread(void *u) { (void)u; made = build(); C2_thread_end(); return NULL; }
static void run(const char *how, C2 *c) {
    int (*f)(void) = (int (*)(void))C2_get(c, "f");
    bt = NULL;
    f();
    printf("%s: call stack %s\n%s\n", how, bt && strstr(bt, "f") ? "has f" : "is EMPTY", bt ? bt : "(null)");
}
int main(void) {
    C2 *a = build();                      // compiled here, run here: f's frame shows
    run("same thread", a);
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 8u << 20);
    pthread_t t;
    pthread_create(&t, &at, on_thread, NULL);
    pthread_join(t, NULL);
    run("compiled on another thread", made);   // expected: f's frame; got: none
    C2_delete(a); C2_delete(made);
    return 0;
}
