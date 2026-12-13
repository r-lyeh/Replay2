// build.h: this program built again from its own sources, beside it (Make.bat; make elsewhere), while it runs: Help > Rebuild and
// restart, and the assistants' build tool. The running program's file is set aside first (Windows keeps it locked).
#pragma once
#include <stdbool.h>

bool build_can(void);                     // its sources are here
bool build_start(bool fast);              // on a thread (false: one is going). fast: optimized (/O2; make always is)
int  build_state(void);                   // 0 none, 1 going, 2 done
char *build_take(bool *ok);               // done: what the compiler said (malloc'd by SDL), and it's none again; NULL: not done
void build_exe(char *out, int cap);       // the program's file
