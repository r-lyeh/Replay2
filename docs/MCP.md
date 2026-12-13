# An assistant driving the editor (MCP)

MCP (the Model Context Protocol) is how an AI assistant uses a program's tools. With it, Claude (or another) works in the
editor that's running: it sees the world, changes it, plays it, looks at the screen and reads the log.

**Claude's desktop app**: **Help > Add to Claude...** in the editor: Claude opens and asks, or a window says how. By hand: in
Claude, Settings > Desktop app > Extensions > Manage, and drag `replay.mcpb` (in this folder) onto the box with a + there, not onto
a chat (there it's only attached). Then Install. No file to edit. In the editor, **Help > Let an assistant drive it (MCP)** has to be on
(Add to Claude turns it on; without an editor open, Claude's `open` starts one with it on). Replay² is found where its editor
last started; else say where in the extension's settings. The same file is for Windows, macOS and Linux
(`replay --mcpb replay.mcpb` makes it again: when the tools change).

**Any other assistant**:

1. In the editor: **Help > Let an assistant drive it (MCP)** (kept in replay.ini; off until then). Or start it with
   `replay --assistant games/Pong`.
2. In the assistant, a server whose command is this program with `--mcp`:
   `{ "mcpServers": { "replay2": { "command": "C:\\prj\\replay2\\replay.exe", "args": ["--mcp"] } } }`
   For Claude Code: `claude mcp add replay2 -- C:\prj\replay2\replay.exe --mcp`.

| Tool | What it does |
|---|---|
| `state` | the world, playing or not, the tick and hash, systems that don't compile or crashed, a breakpoint's variables, times |
| `open` | a world (starts an editor if none is listening); `headless: true`: in an editor of its own with no window |
| `tree`, `get` | the nodes; a node's components |
| `set`, `unset` | a component written or taken off, a node removed: undo steps |
| `edit` | undo, redo, save |
| `play` | play, pause, stop, step N ticks, continue |
| `seek`, `key` | a tick of the session; a key held for some ticks, or while an expression is true (`when`: to play against its user) |
| `screenshot` | the window, or the game alone |
| `log` | its last lines |
| `video` | the session so far as an .mp4 (sound too), or how the last one is going |
| `online` | host, join, watch, who's in, kick, leave |
| `console` | a line of C² in the world; stopped at a breakpoint, in the function there, its variables with it |
| `build` | Replay² itself, from its sources |
| `quit` | the headless editor closed |
| `breakpoint` | set, taken off |

**What it's let do.** The editor listens on this computer only (127.0.0.1), with a password made anew each time, in a file only
your user reads. An assistant with it can do in the editor what you can: `console` runs code, `edit save` writes the world's
files. Nothing is sent anywhere by Replay²; what the assistant reads goes where the assistant sends it.

`replay --mcp` (editor/mcp.c) speaks JSON-RPC on its input and output and passes each call to the editor over a socket; the
editor answers between frames, one a frame.

## Headless

`open` with `headless: true` starts an editor with no window (`replay --hidden`), beside yours: it draws all the same, off the
screen, so `screenshot` works; it makes no sound, and leaves your settings (replay.ini) and saved games alone. The tools go to it
until an `open` with `headless: false`. It ends with `quit`, or a minute after the assistant is gone.

## Building itself

`build` runs Make.bat (or make) beside the program and says what the compiler said. What's running isn't stopped: its file is set
aside (`replay_was*.exe`, gone at the next build). In the editor: **Help > Rebuild and restart**.
