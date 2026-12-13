# The editor's fonts

Unpacked from CUI's cui.c (where they were embedded, compressed), so our own UI stack (editor/ux) has them as files:

- Inter-Regular.ttf, Inter-Medium.ttf: Inter, by Rasmus Andersson, SIL Open Font License 1.1 (LICENSE-Inter.txt)
- Geist-Medium.ttf, GeistMono.ttf: Geist and Geist Mono, by Vercel, SIL Open Font License 1.1
- Lucide.ttf: Lucide's icons as a font (private use code points U+E038..E596, the same as CUI_ICON_*; the editor's 173, subset from lucide-static 1.96 with pin, pin-off, dices, eraser and mountain), ISC License

As CUI ships them: subsets (the Latin glyphs the editor uses), unchanged otherwise.
