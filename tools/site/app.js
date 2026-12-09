// Keel docs site behaviour: theme, Keel syntax highlighting, copy buttons, search, TOC tracking, mermaid.
(function () {
  "use strict";
  const $ = (s, r = document) => r.querySelector(s);
  const $$ = (s, r = document) => Array.from(r.querySelectorAll(s));
  const esc = (s) => s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");

  // ---- theme
  window.keelToggleTheme = function () {
    const next = document.documentElement.dataset.theme === "dark" ? "light" : "dark";
    document.documentElement.dataset.theme = next;
    try { localStorage.setItem("keel-theme", next); } catch (e) {}
    rerenderMermaid();
  };

  // ---- Keel highlighter (one pass, ordered alternation)
  const KW = "fn let var if else while for loop in match return break continue struct enum type trait impl use pub const spec ghost lemma trusted extern asm as test self true false never where by with fuel effects";
  const SPEC = "requires ensures invariant decreases law forall exists old result assert assume reveal";
  const TYPES = "u8 u16 u32 u64 usize i8 i16 i32 i64 isize bool str int nat seq set map Self";
  const kw = new Set(KW.split(" ")), spec = new Set(SPEC.split(" ")), types = new Set(TYPES.split(" "));
  const TOKEN = /(\/\/[^\n]*)|("(?:\\.|[^"\\])*")|(b'(?:\\.|[^'\\])')|(@[A-Za-z_]\w*)|(\b0x[0-9A-Fa-f_]+\w*|\b0b[01_]+\w*|\b\d[\d_]*(?:[iu](?:8|16|32|64|size))?\b)|(<==>|==>|\+%|-%|\*%)|([A-Za-z_]\w*)/g;
  function highlightKeel(src) {
    let out = "", last = 0, m;
    TOKEN.lastIndex = 0;
    while ((m = TOKEN.exec(src))) {
      out += esc(src.slice(last, m.index));
      const t = m[0];
      let cls = null;
      if (m[1]) cls = "com"; else if (m[2] || m[3]) cls = "str"; else if (m[4]) cls = "attr";
      else if (m[5]) cls = "num"; else if (m[6]) cls = "op";
      else if (spec.has(t)) cls = "spec"; else if (kw.has(t)) cls = "kw";
      else if (types.has(t) || /^[A-Z][A-Za-z0-9]*$/.test(t) && !/^[A-Z0-9_]+$/.test(t)) cls = "type";
      out += cls ? `<span class="tk-${cls}">${esc(t)}</span>` : esc(t);
      last = m.index + t.length;
    }
    return out + esc(src.slice(last));
  }
  function highlightShell(src) {
    return src.split("\n").map((l) => {
      const i = l.indexOf("#");
      return i >= 0 && (i === 0 || /\s/.test(l[i - 1])) ? esc(l.slice(0, i)) + `<span class="tk-com">${esc(l.slice(i))}</span>` : esc(l);
    }).join("\n");
  }
  $$("pre > code").forEach((c) => {
    const lang = (c.className.match(/language-(\w+)/) || [])[1];
    if (lang === "keel") c.innerHTML = highlightKeel(c.textContent);
    else if (lang === "sh" || lang === "toml") c.innerHTML = highlightShell(c.textContent);
    const b = document.createElement("button");
    b.className = "copy"; b.textContent = "copy";
    b.onclick = () => { navigator.clipboard && navigator.clipboard.writeText(c.textContent); b.textContent = "copied"; setTimeout(() => (b.textContent = "copy"), 1200); };
    c.parentElement.appendChild(b);
  });

  // ---- search
  const q = $("#q"), res = $("#results"), P = window.KEEL_PREFIX || "";
  let sel = -1;
  function search(term) {
    term = term.trim().toLowerCase();
    if (term.length < 2) { res.classList.remove("open"); return; }
    const words = term.split(/\s+/);
    const scored = [];
    for (const p of window.KEEL_INDEX || []) {
      const t = p.t.toLowerCase(), s = p.s.toLowerCase(), x = p.x.toLowerCase();
      let score = 0, ok = true;
      for (const w of words) {
        const st = t.includes(w) ? 10 : 0, ss = s.includes(w) ? 4 : 0, sx = x.includes(w) ? 1 : 0;
        if (!st && !ss && !sx) { ok = false; break; }
        score += st + ss + sx;
      }
      if (ok) scored.push([score + (t.startsWith(words[0]) ? 5 : 0), p]);
    }
    scored.sort((a, b) => b[0] - a[0]);
    res.innerHTML = scored.slice(0, 12).map(([, p]) => {
      const i = p.x.toLowerCase().indexOf(words[0]);
      const snip = i >= 0 ? "…" + p.x.slice(Math.max(0, i - 40), i + 80) + "…" : p.s;
      return `<a href="${P}${p.u}"><span class="k">${esc(p.k)}</span>${esc(p.t)}<small>${esc(snip)}</small></a>`;
    }).join("") || `<a><small>No results for “${esc(term)}”</small></a>`;
    sel = -1; res.classList.add("open");
  }
  if (q) {
    q.addEventListener("input", () => search(q.value));
    q.addEventListener("keydown", (e) => {
      const items = $$("a", res);
      if (e.key === "ArrowDown") { sel = Math.min(sel + 1, items.length - 1); e.preventDefault(); }
      else if (e.key === "ArrowUp") { sel = Math.max(sel - 1, 0); e.preventDefault(); }
      else if (e.key === "Enter" && items[Math.max(sel, 0)]) { location.href = items[Math.max(sel, 0)].href; }
      else if (e.key === "Escape") { res.classList.remove("open"); q.blur(); }
      items.forEach((a, i) => a.classList.toggle("sel", i === sel));
    });
    document.addEventListener("keydown", (e) => { if (e.key === "/" && document.activeElement !== q) { e.preventDefault(); q.focus(); } });
    document.addEventListener("click", (e) => { if (!e.target.closest(".search")) res.classList.remove("open"); });
  }

  // ---- TOC highlighting
  const tocLinks = $$(".toc a");
  if (tocLinks.length && "IntersectionObserver" in window) {
    const map = new Map(tocLinks.map((a) => [decodeURIComponent(a.getAttribute("href").slice(1)), a]));
    const obs = new IntersectionObserver((ents) => {
      ents.forEach((en) => { if (en.isIntersecting) { tocLinks.forEach((a) => a.classList.remove("on")); const a = map.get(en.target.id); a && a.classList.add("on"); } });
    }, { rootMargin: "-60px 0px -70% 0px" });
    map.forEach((_, id) => { const h = document.getElementById(id); h && obs.observe(h); });
  }

  // ---- mermaid (module script sets window.keelMermaid; offline: diagrams stay as readable source)
  const sources = $$("pre.mermaid").map((el) => el.textContent);
  function themeVars() {
    const dark = document.documentElement.dataset.theme === "dark";
    return { theme: "base", themeVariables: dark
      ? { background: "#121921", primaryColor: "#1b2836", primaryTextColor: "#dfe5ee", primaryBorderColor: "#6fb3e4", lineColor: "#7c8796", secondaryColor: "#2a2116", tertiaryColor: "#151c25", fontFamily: "ui-sans-serif, sans-serif" }
      : { background: "#fffdf8", primaryColor: "#eef4f9", primaryTextColor: "#1a2230", primaryBorderColor: "#1d5c86", lineColor: "#7a8494", secondaryColor: "#f6ead9", tertiaryColor: "#f8f6f1", fontFamily: "ui-sans-serif, sans-serif" } };
  }
  async function render() {
    const m = window.keelMermaid; if (!m) return;
    m.initialize(Object.assign({ startOnLoad: false, securityLevel: "strict", flowchart: { htmlLabels: true } }, themeVars()));
    const els = $$("pre.mermaid");
    els.forEach((el, i) => { el.removeAttribute("data-processed"); el.textContent = sources[i]; });
    try { await m.run({ nodes: els }); } catch (e) { console.warn("mermaid:", e); }
  }
  function rerenderMermaid() { render(); }
  window.keelRenderMermaid = render;
  if (window.keelMermaid) render();
})();
