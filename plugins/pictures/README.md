# Picture viewer

*plugins/pictures*, in the Plugins menu under **Graphics**.

The texture viewer (Replay's texviewer): a picture opened from the Assets panel, to look at.
The wheel zooms at the mouse (from a quarter of fitting to 64x); drag (left or middle button) pans, any size;
double-click: 1:1 there, again: fit. Fit, 1:1, a checkerboard behind transparent ones, a pixel grid from 8x;
its size, and the pixel under the mouse. It shows the file again when it changes (saved in another program).

Opens: .png, .jpg, .jpeg, .bmp, .tga.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
