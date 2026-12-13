/* Site-wide settings, read by site.js on every page.
   Edit here, not in each page: name, header links, docs sidebar, footer.
   Paths are relative to the web/ folder (every page lives in web/ itself). */
window.SITE = {
  name: "REPLAY",          // the wordmark, drawn in Anton
  sup: "²",                // small mark after it (leave "" for none)
  title: "Replay²",        // used in <title> suffixes and the footer
  version: "M6",           // the chip in the header; "" hides it
  versionHref: "index.html#status",

  // header links, left to right. external: true opens in a new tab.
  nav: [
    { label: "overview", href: "index.html" },
    { label: "api", href: "api.html" },
    { label: "components", href: "components.html" },
    { label: "replay v1", href: "https://github.com/r-lyeh/replay", external: true },
  ],

  // the docs sidebar (pages with <aside class="side" data-side>): groups of pages.
  // The page you're on also lists its own h2/h3 headings under its entry.
  docs: [
    { group: "start", pages: [
      { label: "overview", href: "index.html" },
    ]},
    { group: "reference", pages: [
      { label: "systems api (rp_*)", href: "api.html" },
    ]},
    { group: "site", pages: [
      { label: "components", href: "components.html" },
    ]},
  ],

  footer: {
    left: "Replay² · a game engine and editor in C and C²",
    links: [
      { label: "replay v1", href: "https://github.com/r-lyeh/replay" },
      { label: "C²", href: "https://github.com/r-lyeh/C2" },
      { label: "CUI", href: "https://github.com/yappologistic/CUI" },
    ],
  },
};
