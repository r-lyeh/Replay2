# Node graph

*plugins/nodegraph*, in the Plugins menu under **Code**.

C and C² code as a node graph (Replay's plugins/nodegraph, its first level: reading). The code stays
the truth: the graph is made from the Code panel's text (unsaved edits too) or the file (editor/engine/codegraph.h), and made again when either changes.
The Code panel's Graph button opens its system here; any .c2, .c or .h file opens here too.
One node per statement; a function is a frame, its flow left to right (white wires, triangles on the headers): an
if's branches to its right (then on its row, else below), a loop's body under it (wired back to it). Variables are
coloured wires from where they're declared to where they're read (a parameter, or a name read often: no wire, as in
Replay). Pick a node: its code in the Inspector; double-click it: its code typed on it (Enter applies). Drag nodes to look
around them (not kept: the layout is the code's); right or middle drag pans, the wheel zooms; Fit: all of it.
Editing (Replay's next level, its first steps): the code is changed where it is, in the Code panel's text (unsaved
until Save there), and the graph made again from it; an edit that would stop a .c2 / .c file compiling is refused
(the error said), as Replay keeps only edits that still parse: a node's code (a compound's: its header), Earlier / Later (among the statements of its block),
Delete (the key: all the nodes picked; a loop or an if: with its body), Add after (a new statement, its indent).
A move that would put a declaration after a statement reading it is refused.
Rewiring: drag a statement's flow out (its header's triangle) onto another's flow in: that one moves to come
right after it (its lines, re-indented; into a loop or a branch too). A right click in a function: a statement
to add there (after the one to its left; its first, when none). Where you drag nodes is kept in the code as
//@node lines (offsets from the code's layout), as Replay's --@node, so a file reads the same in both.
Ctrl+Z / Ctrl+Y (as many as edits). Not while the Code panel has unsaved edits of the same file (save them first).
Annotations, in the code (codegraph.h): where nodes were dragged (//@node dx dy, with a colour, faded), a function
moved by its title bar (//@frame), comment boxes (a right click: //@comment; their bar moves them, their corner
sizes them), ties (a line across wires: a left drag from a wire, or Shift / Alt + right drag; //@tie and the wires' via=; Ctrl + click picks several: dragged together, aligned from their menu, Delete unties them). N changes: the states the graph
was made from; a click diffs one against the graph as it is. F9 (or Breakpoint): the world stops when it runs that
statement (a red dot); stopped, its node is outlined and the Code panel shows the line and its variables (F5 on,
F10 over, F11 into, Shift+F11 out).

Opens: .c2, .c, .h.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.

While the game plays, the graph shows what ran: the flow of the last tick in orange, each value by the read it goes into,
a node's tip with how many times it ran and its variables (not when the text shown isn't the one running). Right click >
Collapse to function: the statements picked (one block, one after another) become a function and a call. On a function,
Parameters: one more or one less, its calls follow. Arrows: what's picked moves on the grid (Shift: 100); nothing: the view.

A variable's pin and wires have its type's colour (the legend says which). Ctrl+A picks all, Ctrl+D picks none, a double click on
the background fits it all, the mouse over a pin lights what it's joined to.

Values are edited where they're written: a number in a node's code is dragged sideways (its own decimals; Shift: ten times faster) or
clicked and typed, a true / false clicked, a text clicked and typed. A name a node declares (its right side), or a function's title, double-clicked: renamed
everywhere it's used. A comment box folds into its title (the triangle): what's in it is hidden, its wires go to the title's sides; folds are kept between sessions.
Right click a function > Gives back: another type, its returns following. Right click a struct > Fields: one more, or one less (not while it's used).
