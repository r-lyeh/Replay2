// mcp.h: the running editor driven by an assistant (Claude and others) through MCP, the Model Context Protocol:
// the world read and changed (undo steps), played, stepped, its keys pressed, screenshots, the log, breakpoints.
//
//   assistant <-> `replay --mcp` (JSON-RPC, a line a message, on its input and output) <-> 127.0.0.1 <-> the editor
//
//   Off until Help > "Let an assistant drive it (MCP)" is checked (replay.ini's [assistant]), or --assistant. The editor then
//   listens on this computer only, at a port and with a password made anew each time, both in a file of the user's
//   (SDL_GetPrefPath), which `replay --mcp` reads. Its console tool runs code: what it's let do, it does as you.
#pragma once
#include "editor.h"
#include <stdbool.h>

typedef struct mcp_host {                 // what the main loop has
    editor *ed;
    world **w;
    code **c;
    timeline **t;
    rd_backend *rd;
    rd_target *game, *ui;
    void (*ticks)(timeline *t, int n);
} mcp_host;

bool mcp_start(void);                     // listens (false: it can't)
void mcp_stop(void);
bool mcp_on(void);
void mcp_headless(void);                  // this editor has no window: before mcp_start
bool mcp_done(void);                      // (that one) told to quit, or its assistant is gone
void mcp_frame(double ms);                // how long each took (state says)
bool mcp_busy(void);                      // somebody asked something in the last seconds: no waiting between frames
void mcp_poll(const mcp_host *h, bool at_break);   // a frame: what's asked, answered (at_break: stopped mid-tick: nothing that needs ticks)
void mcp_heard(int level, const char *text);       // a line of the Log
int  mcp_bridge(const char *exe);         // --mcp: the assistant's side, till its input ends. exe: to start an editor when asked
// for tests: a tool called ({ name, arguments }) -> the MCP result
value mcp_call(const mcp_host *h, const char *tool, const value *args, bool at_break);
// a value as strict JSON, on one line (malloc'd)
char *json_write(const value *v);
// Claude's desktop app's extension (replay.mcpb, beside the program: `replay --mcpb replay.mcpb` makes it): opened or dragged there,
// the app offers to install it; it runs this program with --mcp, found by what mcp_here writes each time the editor starts
bool mcp_extension(const char *out);
void mcp_here(void);
