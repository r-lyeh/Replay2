// feedback.h: Help > Send feedback: what happened, in a line; the project's page for a new issue opens in the browser with it
// written (what this program is, the system, the world's name, the Log's last lines if wanted): it's read, added to and sent there,
// by the person, signed in. Nothing leaves this machine before that. Folders are shown from the home folder's ~.
#pragma once
#include <stdbool.h>
#include "ux/ux.h"

enum { FEEDBACK_URL = 2000 };             // (what every system's "open this address" takes)
// the whole report (malloc'd): log: NULL, none; its last `lines`
char *feedback_text(const char *what, const char *gpu, const char *world, const ux_log *log, int lines);
// the address, FEEDBACK_URL long at most: as many of the Log's last lines as fit. -> how many did (-1: not even the text: cut)
int feedback_url(const char *what, const char *gpu, const char *world, const ux_log *log, char out[FEEDBACK_URL]);
