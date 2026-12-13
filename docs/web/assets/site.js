/* Replay² site behaviour. No dependencies, works from file:// and any static host.
   Reads window.SITE (site-config.js). Everything here is progressive: pages still
   read fine without it, they just lose the header, copy buttons and colours. */
(function () {
  "use strict";
  var SITE = window.SITE || { name: "SITE", nav: [], docs: [], footer: {} };
  var $ = function (s, r) { return (r || document).querySelector(s); };
  var $$ = function (s, r) { return Array.prototype.slice.call((r || document).querySelectorAll(s)); };
  var reduced = window.matchMedia && matchMedia("(prefers-reduced-motion: reduce)").matches;

  function esc(s) { return String(s).replace(/[&<>"]/g, function (c) { return { "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]; }); }
  function file(href) { // last path part, "" -> index.html
    try { var u = new URL(href, location.href); var p = u.pathname.split("/").pop(); return (p || "index.html").toLowerCase(); } catch (e) { return ""; }
  }
  var here = file(location.href);
  function isHere(href) { // a local page link (no scheme, no #) to the page we're on
    return !/^[a-z]+:/i.test(href) && href.indexOf("#") < 0 && file(href) === here;
  }

  /* ---- 1. ink filters (used by CSS as url(#ink), url(#stamp)) ---- */
  var defs = '<svg width="0" height="0" style="position:absolute" aria-hidden="true" focusable="false"><defs>' +
    '<filter id="ink" x="-5%" y="-5%" width="110%" height="110%"><feTurbulence type="fractalNoise" baseFrequency=".03 .04" numOctaves="2" seed="3"/><feDisplacementMap in="SourceGraphic" scale="1.8" xChannelSelector="R" yChannelSelector="G"/></filter>' +
    '<filter id="stamp" x="-5%" y="-10%" width="110%" height="120%"><feTurbulence type="fractalNoise" baseFrequency=".06 .09" numOctaves="2" seed="5"/><feDisplacementMap in="SourceGraphic" scale="3" xChannelSelector="R" yChannelSelector="G"/></filter>' +
    '</defs></svg>';
  document.body.insertAdjacentHTML("afterbegin", defs);

  /* ---- 2. brand mark + header + footer ---- */
  var MARK = '<svg class="mark" viewBox="0 0 32 32" aria-hidden="true"><path d="M16 3a13 13 0 1 1-12.4 9" fill="none" stroke="currentColor" stroke-width="4" stroke-linecap="square"/><path d="M1 4l8 1-3 7z" fill="currentColor"/><path d="M12 10l10 6-10 6z" fill="currentColor"/></svg>';
  function lockup(tag) {
    return '<' + tag + ' class="lockup"' + (tag === "a" ? ' href="index.html"' : "") + ' aria-label="' + esc(SITE.title || SITE.name) + '">' + MARK +
      '<span class="word">' + esc(SITE.name) + (SITE.sup ? "<sup>" + esc(SITE.sup) + "</sup>" : "") + "</span></" + tag + ">";
  }
  $$("[data-lockup]").forEach(function (el) { el.outerHTML = lockup("div"); });

  var head = $("header[data-site]");
  if (head) {
    head.className = "top";
    var links = (SITE.nav || []).map(function (l) {
      var cur = isHere(l.href) ? ' aria-current="page"' : "";
      var ext = l.external ? ' target="_blank" rel="noopener"' : "";
      return '<a href="' + esc(l.href) + '"' + cur + ext + ">" + esc(l.label) + (l.external ? " \u00bb" : "") + "</a>";
    }).join("");
    if (SITE.version) links += '<a class="chip on" href="' + esc(SITE.versionHref || "#") + '"><span class="dot live"></span>' + esc(SITE.version) + "</a>";
    head.innerHTML = '<div class="top-in">' + lockup("a") + '<button class="menu-btn" aria-expanded="false" aria-label="menu">menu</button><nav>' + links + "</nav></div>";
    var mb = $(".menu-btn", head);
    mb.addEventListener("click", function () { var o = head.classList.toggle("open"); mb.setAttribute("aria-expanded", o); });
  }
  var foot = $("footer[data-site]");
  if (foot) {
    var f = SITE.footer || {};
    foot.className = "foot";
    foot.innerHTML = '<div class="foot-in"><span>' + esc(f.left || "") + "</span><span>" +
      (f.links || []).map(function (l) { return '<a href="' + esc(l.href) + '">' + esc(l.label) + "</a>"; }).join(" · ") + "</span></div>";
  }

  /* ---- 3. heading ids + anchors ---- */
  var used = {};
  $$("[id]").forEach(function (e) { used[e.id] = 1; });
  function slug(t) {
    var s = t.toLowerCase().replace(/[^\w\u00c0-\u024f]+/g, "-").replace(/^-+|-+$/g, "") || "s";
    var o = s, i = 2; while (used[s] && !used[s].nodeType) s = o + "-" + i++;
    used[s] = 1; return s;
  }
  $$(".doc h2, .doc h3, .band h2, .api > h3").forEach(function (h) {
    if (h.closest(".api") && h.tagName === "H3" && !h.id && h.parentNode.id) return; // the .api section carries the id
    if (!h.id) h.id = slug(h.textContent);
    if (!$(".anchor", h)) h.insertAdjacentHTML("beforeend", '<a class="anchor" href="#' + h.id + '" aria-label="link to this section">#</a>');
  });

  /* ---- 4. docs sidebar: pages from SITE.docs, this page's headings under it ---- */
  var side = $("aside[data-side]");
  if (side) {
    var doc = $(".doc") || document.body;
    var heads = $$("h2[id], .api[id], h3[id]", doc).filter(function (h) { return !h.closest(".api") || h.classList.contains("api"); });
    function toc() {
      return heads.map(function (h) {
        var lvl = h.tagName === "H2" ? 2 : 3;
        var label = h.classList.contains("api") ? ($("h3 code", h) || $("h3", h) || h).textContent : h.textContent.replace(/#$/, "");
        return '<li><a class="lvl' + lvl + '" href="#' + h.id + '">' + esc(label.trim()) + "</a></li>";
      }).join("");
    }
    var html = '<input type="search" placeholder="filter..." aria-label="filter the sidebar"><nav>';
    var placed = false;
    (SITE.docs || []).forEach(function (g) {
      html += '<div class="grp">' + esc(g.group) + "</div><ul>";
      g.pages.forEach(function (p) {
        var cur = isHere(p.href);
        html += '<li><a href="' + esc(p.href) + '"' + (cur ? ' aria-current="page" class="on"' : "") + ">" + esc(p.label) + "</a></li>";
        if (cur) { html += toc(); placed = true; }
      });
      html += "</ul>";
    });
    if (!placed && heads.length) html += '<div class="grp">on this page</div><ul>' + toc() + "</ul>";
    side.innerHTML = '<button class="side-btn" type="button" aria-expanded="false">contents \u2193</button>' + html + "</nav>";
    var sb = $(".side-btn", side);
    if (matchMedia("(width <= 820px)").matches) side.classList.add("collapsed");
    sb.addEventListener("click", function () { var c = side.classList.toggle("collapsed"); sb.setAttribute("aria-expanded", !c); });
    $$("nav a", side).forEach(function (a) { a.addEventListener("click", function () { if (matchMedia("(width <= 820px)").matches) side.classList.add("collapsed"); }); });
    var q = $("input", side);
    q.addEventListener("input", function () {
      var v = q.value.trim().toLowerCase();
      $$("li", side).forEach(function (li) { li.hidden = v && li.textContent.toLowerCase().indexOf(v) < 0; });
    });
    // scroll spy
    if ("IntersectionObserver" in window && heads.length) {
      var links = {};
      $$('a[href^="#"]', side).forEach(function (a) { links[a.getAttribute("href").slice(1)] = a; });
      var spy = new IntersectionObserver(function (es) {
        es.forEach(function (e) {
          if (!e.isIntersecting) return;
          $$("a.lvl2.on, a.lvl3.on", side).forEach(function (a) { a.classList.remove("on"); });
          var a = links[e.target.id]; if (a) a.classList.add("on");
        });
      }, { rootMargin: "-10% 0px -75% 0px" });
      heads.forEach(function (h) { spy.observe(h); });
    }
  }

  /* ---- 5. syntax colours: <pre><code class="lang-c|lang-c2|lang-json5|lang-sh"> ---- */
  var KW = /^(?:if|else|for|while|do|switch|case|default|break|continue|return|goto|sizeof|typedef|struct|union|enum|static|extern|const|volatile|inline|register|restrict|auto|_Static_assert|_Alignof|_Alignas|_Thread_local|_Generic|import|export|module|defer|true|false|NULL|nullptr|null)$/;
  var TY = /^(?:void|char|short|int|long|float|double|signed|unsigned|bool|_Bool|size_t|ssize_t|ptrdiff_t|u?int(?:8|16|32|64)_t|u8|u16|u32|u64|i8|i16|i32|i64|f32|f64|uintptr_t|intptr_t|[A-Z]\w*_t|\w+_t)$/;
  var CRE = /(\/\/[^\n]*|\/\*[\s\S]*?\*\/)|("(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*')|(^[ \t]*#[ \t]*\w+)|(\b(?:0x[\da-fA-F]+|\d+(?:\.\d*)?(?:[eE][+-]?\d+)?)[uUlLfF]*\b)|([A-Za-z_]\w*)/gm;
  var SRE = /(#[^\n]*)|("(?:\\.|[^"\\\n])*"|'[^'\n]*')|((?:^|\s)--?[\w-]+)|(^\s*(?:\$|>)\s)/gm;
  function hl(src, lang) {
    var out = "", last = 0, m;
    var re = lang === "sh" ? SRE : CRE;
    re.lastIndex = 0;
    while ((m = re.exec(src))) {
      out += esc(src.slice(last, m.index));
      var t = m[0], cls;
      if (lang === "sh") cls = m[1] ? "c" : m[2] ? "s" : m[3] ? "k" : "o";
      else if (m[1]) cls = "c"; else if (m[2]) cls = "s"; else if (m[3]) cls = "p"; else if (m[4]) cls = "n";
      else cls = KW.test(t) ? "k" : TY.test(t) ? "t" : /^\s*\(/.test(src.slice(m.index + t.length)) ? "f" : "";
      out += cls ? '<span class="tk-' + cls + '">' + esc(t) + "</span>" : esc(t);
      last = m.index + t.length;
    }
    return out + esc(src.slice(last));
  }
  $$('pre code[class*="lang-"]').forEach(function (c) {
    var lang = (c.className.match(/lang-(\w+)/) || [])[1];
    var mode = /^(c|c2|h|cpp|json5?|js|glsl)$/.test(lang) ? "c" : /^(sh|bat|cmd|ps)$/.test(lang) ? "sh" : "";
    if (mode) c.innerHTML = hl(c.textContent, mode);
  });

  /* ---- 6. copy buttons: every <pre>, every .cmd ---- */
  function copyText(t, btn) {
    function ok() { btn.textContent = "copied"; btn.classList.add("done"); setTimeout(function () { btn.textContent = "copy"; btn.classList.remove("done"); }, 1400); }
    if (navigator.clipboard && window.isSecureContext) navigator.clipboard.writeText(t).then(ok, fallback); else fallback();
    function fallback() { var a = document.createElement("textarea"); a.value = t; a.style.position = "fixed"; a.style.opacity = "0"; document.body.appendChild(a); a.select(); try { document.execCommand("copy"); ok(); } catch (e) {} a.remove(); }
  }
  $$("pre").forEach(function (p) {
    if (p.hasAttribute("data-nocopy")) return;
    var host = p.parentNode.classList.contains("code") ? $(".code-head", p.parentNode) : null;
    if (host && $(".copy", host)) return;
    var b = document.createElement("button"); b.className = "copy"; b.type = "button"; b.textContent = "copy";
    b.addEventListener("click", function () { copyText(($("code", p) || p).textContent.replace(/\n$/, ""), b); });
    if (host) host.appendChild(b); else p.appendChild(b);
  });
  $$(".cmd").forEach(function (c) {
    if ($(".copy", c)) return;
    var b = document.createElement("button"); b.className = "copy"; b.type = "button"; b.textContent = "copy";
    b.addEventListener("click", function () { copyText($("code", c).textContent, b); });
    c.appendChild(b);
  });

  /* ---- 7. tabs: .tabs > .tab-bar > button[data-tab=X] + .tab-panel[data-tab=X] ---- */
  $$(".tabs").forEach(function (t, ti) {
    var btns = $$(".tab-bar > button", t), panels = $$(":scope > .tab-panel", t);
    $(".tab-bar", t).setAttribute("role", "tablist");
    function show(name) {
      btns.forEach(function (b) { b.setAttribute("aria-selected", b.dataset.tab === name); b.tabIndex = b.dataset.tab === name ? 0 : -1; });
      panels.forEach(function (p) { p.hidden = p.dataset.tab !== name; });
    }
    btns.forEach(function (b, i) {
      b.type = "button"; b.setAttribute("role", "tab");
      b.addEventListener("click", function () { show(b.dataset.tab); });
      b.addEventListener("keydown", function (e) {
        var d = e.key === "ArrowRight" ? 1 : e.key === "ArrowLeft" ? -1 : 0; if (!d) return;
        var n = btns[(i + d + btns.length) % btns.length]; show(n.dataset.tab); n.focus();
      });
    });
    panels.forEach(function (p) { p.setAttribute("role", "tabpanel"); });
    var first = btns.filter(function (b) { return b.hasAttribute("data-default"); })[0] || btns[0];
    if (first) show(first.dataset.tab);
  });

  /* ---- 8. bars grow when they scroll into view ---- */
  var bars = $$(".bars");
  if (reduced || !("IntersectionObserver" in window)) bars.forEach(function (b) { b.classList.add("in"); });
  else {
    var bo = new IntersectionObserver(function (es) { es.forEach(function (e) { if (e.isIntersecting) { e.target.classList.add("in"); bo.unobserve(e.target); } }); }, { threshold: .25 });
    bars.forEach(function (b) { bo.observe(b); });
  }

  /* ---- 9. title suffix ---- */
  if (SITE.title && document.title.indexOf(SITE.title) < 0) document.title = (document.title ? document.title + " · " : "") + SITE.title;
})();
