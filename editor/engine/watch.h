// watch.h: folders with files that may be saved while the editor runs (the open world's: its systems, components, pictures;
// plugins/), for hot reload. A thread hears of changes below them: from Windows itself (nothing is read while nothing
// changes); elsewhere it adds up their files' names, sizes and times every 2 s. What polls asks if anything
// moved, and looks at the disk itself only then: the editor's frames don't wait for it.
#pragma once
#include <stdbool.h>

void watch_start(void);                   // (not started: watch_same is false: everything polls as it did, tests, headless runs)
void watch_stop(void);
void watch_look(void);                    // look once, whatever was heard (the window has the focus back: something was saved elsewhere, maybe
                                          // on a drive that doesn't say so)
// nothing changed below that folder since the last time this said so (*last: the asker's, 0 at first)? false: look
bool watch_same(const char *dir, unsigned *last);
