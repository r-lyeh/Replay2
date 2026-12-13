# docs/web: the Replay² website

A small static site: the project's landing page and its API docs. Plain HTML, one CSS file, one JS file.
No build step, no dependencies, no CDN: open `index.html` from disk or put the folder on any static host
(GitHub Pages, a server's folder) as it is.

This file is for whoever fills the site with content (people or agents). Read it before you add a page.

## Files

```
index.html            landing page: hero, then bands (what it is, status, build & run, read, next)
api.html              docs page: the systems API (rp_*), started from docs/SYSTEMS.md
components.html       every component, each above its markup (sample data: keep it that way)
_template.html        copy this to start a docs page
assets/site-config.js site name, header links, docs sidebar, footer   <- edit this for site-wide changes
assets/site.css       the whole look; tokens (colours, fonts, sizes) at the top in :root
assets/site.js        header/footer, sidebar, anchors, copy buttons, tabs, code colours, bars
assets/fonts/         IBM Plex Mono, IBM Plex Sans Condensed, Anton (woff2, SIL OFL: LICENSE-*.txt)
```

## Adding a page

1. Copy `_template.html` to `web/<name>.html` (keep every page directly in `web/`: all paths are `assets/...`).
2. Set `<title>`, the description, the crumbs, `<h1>`, the lead.
3. Add it to `SITE.docs` in `assets/site-config.js` (the sidebar), and to `SITE.nav` if it belongs in the header.
4. Fix the `.pager` links of its neighbours.

The sidebar lists the pages from `SITE.docs` and, under the current one, its own `h2`, `h3` and `.api` entries.
Headings get ids and `#` anchors on their own; give one an `id` yourself when other pages link to it.

## Writing content

- Use the components in `components.html`: copy the markup under each one. Don't add inline styles beyond
  `style="--v:.5"` on bars and `style="width:NNch"` on redacted bars.
- API entries: one `<section class="api" id="<function name>">` each (see components.html). The id is the
  function's name, so `api.html#rp_spawn` is its link. The signature goes in `<pre class="sig">`, copied from
  `editor/engine/c2/replay.c2` / `replay.h`, never guessed. Until it's known, leave the `redact` bar there and
  show a real usage line from the docs or the code.
- Code: `<pre><code class="lang-c2">`. Colours for `lang-c`, `lang-c2`, `lang-h`, `lang-json5`, `lang-glsl`
  (C-like) and `lang-sh`, `lang-bat` (shell); any other class shows plain. Escape `<`, `>` and `&` in code.
- Facts come from the repo (README.md, SYSTEMS.md, PLUGINS.md, DESIGN.md, the code). No invented numbers: bars
  and stats need measured data; until then use a `redact` bar.
- Text style: short sentences, lower-case headings (CSS sets h2 in capitals), plain words.
- Links to the repo's markdown docs are relative: `../SYSTEMS.md`.
- Characters: the fonts cover Latin and Latin Extended (`²`, `×`, `—`, `…`, `↓` are fine). Arrows like `→`
  and `↗` aren't in them; write `->` or `»`.

## Changing the look

- Colour: `--accent` (and `--accent-2`, `--on-accent`) in `:root` of `site.css`. Everything accented follows.
- Fonts: `--text` (body), `--head` (h2, labels), `--word` (the wordmark). Files in `assets/fonts/`.
- Sizes: `--fs` (body size), `--page` (max width), `--rail` (sidebar and band rail width), spacing `--s1`..`--s5`.
- Brand: `SITE.name` / `SITE.sup` in site-config.js; the mark (a play triangle in a rewind loop) is the `MARK`
  SVG in site.js.
- The ink look comes from two SVG filters site.js puts in each page (`url(#ink)` for the wordmark and bars,
  `url(#stamp)` for tags, stamps and redacted bars) and a 3.5% noise layer (`body::after`).

## Rules

- Must keep working from `file://` (no fetch, no modules, no absolute `/` paths).
- No external requests (fonts, scripts, analytics).
- Motion only through CSS animations/transitions: the `prefers-reduced-motion` rule turns them all off.
- Check a new page at a phone width (375px) and a desktop width.
