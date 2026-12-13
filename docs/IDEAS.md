# Ideas

Things we mean to do, not scheduled yet (PROGRESS.md has what's planned and done).

## Help > Test UI: a test bench for people

A command, Help > Test UI, opens a window showing every widget of our UI stack (editor/ux) and their combinations,
each with toggles to try its states and options:

- every widget: buttons (plain, primary, icon, disabled), fields (numbers, ranges, text, colours, vectors, enums),
  checkboxes, chips, sliders, tabs (dirty, closable, too many to fit), trees, menus and submenus, the log view,
  the code editor, tips, groups (folded, nested), scroll areas;
- their states side by side: normal, hovered, focused, typing, disabled, changed since saved (the bar and the revert
  arrow), read only;
- toggles for what changes how they look: the theme (dark, light, the Style panel's edits), the font scale, the
  screen's scale (100%, 125%, 150%, 200%), motion on or off, narrow and wide panels, long labels and values (cut
  in their middle), empty ones;
- text samples: every face at every size, next to CUI's while both run, to compare weight and spacing.

A test suite for humans: a change to ux looked at in one place, every case at once, instead of hunting for each
widget across the panels. The automated tests (tests_ux, tests_ux_code) check behaviour; this is for the eyes.

## Help > Send feedback / a bug: as quick as a chat message

A command (and a button in the menu bar) that opens a small box: type what happened, Enter, done. It goes to the
project's GitHub issues, or something like them, with what helps without asking: the version, the system, the last
lines of the Log, the world's name, and optionally a screenshot of the window.

How it reaches GitHub, since a token can't ship inside the editor (anyone could take it):
- simplest: open the browser on GitHub's new-issue page, title and text filled in from the box (a URL with them:
  `https://github.com/<owner>/<repo>/issues/new?title=...&body=...`); the person presses Submit there, signed in.
  Nothing to host, nothing secret. Long logs don't fit a URL: the text is cut, or copied to the clipboard to paste;
- or a small relay of ours (a web function holding the token) that the editor posts to: one click, no account,
  screenshots attached; it needs hosting, and limits against spam;
- or, offline: the report written to a file beside the executable, to send later.
Done: the first (editor/feedback.c), no screenshot (an address can't carry one: paste it there). The relay when it's worth running one.

## Widgets still missing from ux (made when a panel needs them)

- the colour picker's next steps (it's there: a swatch opens it): the eyedropper, the last colours used;
- corner notifications (toasts): "compiling shaders...", "plugin X compiled", a save done; they stack, fade, can
  carry a progress bar and a button (Undo, Show in Log);
- disabled widgets, every one (buttons have it): half their alpha, no input, skipped by keyboard navigation;
- links where Replay had them (the Inspector's paths, the Log's file:line): ux_link is there (a button seen as words),
  only its uses are missing;
- "forbidden" and the crosshair where they fit (the cursors are there: ux_set_mouse_look);
- keyboard navigation (Tab between fields), and tooltips on every widget, not just a few.
Done: menus and submenus (ux_menu_*, ux_context; filtered by typing, scrolled, faded in), modals (ux_window_*: the
unsaved-changes question, Style), hyperlinks (ux_link), the mouse's look (hand, caret, splitters' arrows).
