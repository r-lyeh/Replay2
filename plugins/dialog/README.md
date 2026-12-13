# Dialog

*plugins/dialog*, in the Plugins menu under **Gameplay**.

Conversations with a character (Replay's plugins/dialog, runtime/dialog.lua): .dialog files, text.
    0 Hi! Is this your first visit? [1,2]   line 0, said; the player picks line 1 or 2
    1 Yes, I just arrived -> 3              a line, then line 3 (an answer: picking it goes there)
    3 Awesome! Have fun!                    no arrow: the conversation ends after it
    --                                      the end of a conversation (a scene)
    12 Please! -> 5                         back up (or past a --): this talk ends, the next one starts at 5
    #monster It is said... {...} Scary!     the answer to "Tell me more about monster"
In a line: #word a topic (hearing it, the player learns it), :grin: an emote, {...} three dots, {wait 2} a pause,
// a comment. The tab: the text on the left (its errors under it); on the right the chart (a box a line, arrows
to what comes next; click one: its line in the text) or Play, which talks it through as a game would (the
answers as buttons, then "Tell me more about ..." for the topics heard, and Bye). Ctrl+S saves.

Opens: .dialog.

Templates (Plugins > Gameplay > Dialog > New, New from...; Assets > New): `dialog.dialog`.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
